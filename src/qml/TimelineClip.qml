import QtQuick
import A1Edit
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
    readonly property bool splitChannels: !isVideo && kind === "media" && layout === 2 && (channelMode === 0 || channelMode === 4)
                                          && height >= 56
    readonly property bool hasPrefs: typeof prefs !== "undefined"
    readonly property bool showHeader: isVideo || kind !== "media" || height >= 34 || panel.clipPrefs.audioClipHeader
    readonly property real headerHeight: showHeader ? 14 : 1
    required property bool hasPrev
    required property bool hasNext
    required property real gapBefore
    required property real gapAfter
    property int hotEdges: 0
    required property real speed
    required property bool reverse
    required property int label
    required property bool clipEnabled
    required property int effectCount
    required property bool keyframed
    required property var band
    property Item badgeItem: null
    required property bool throughEdit
    required property int syncOffset
    required property var duplicates
    required property var clipMarkers
    required property string sourceName
    required property int fxState
    required property bool inView
    required property int transInLead
    required property int transOutLead
    required property int transInEase
    required property int transOutEase
    required property var shortfallIn
    required property var shortfallOut
    property Item panel
    readonly property var trackInfo: near ? panel.tracks[row] || ({}) : ({})
    readonly property bool inGroup: panel.dragSet[clipId] === true
    readonly property bool moving: inGroup && panel.dragMode === "move" && !panel.dragCopy && !panel.dragInsert
    readonly property bool trimming: (panel.dragMode === "trim" || panel.dragMode === "ripple" || panel.dragMode === "roll" || panel.dragMode === "stretch")
                                     && (panel.trimId === clipId
                                         || (panel.trimLink !== 0 && link === panel.trimLink && timeline.linkedSelection))
    readonly property real delta: inGroup || trimming || rippling ? panel.dragFrames : 0
    readonly property bool rippling: panel.rippleFollowers[clipId] === true
    readonly property real shownStart: start + (moving || (inGroup && panel.dragMode === "slide") ? delta : 0)
                                       + (trimming && panel.trimHead && panel.dragMode !== "ripple" ? delta : 0)
                                       + (rippling ? (panel.trimHead ? -delta : delta) : 0)
    readonly property real shownLength: length + (trimming ? (panel.trimHead ? -delta : delta) : 0)
    readonly property real shownInUs: inUs + (trimming && panel.trimHead && panel.dragMode !== "stretch" ? delta * usPerFrame * speed : 0)
                                      + (panel.dragMode === "slip" && inGroup ? delta * usPerFrame : 0)
    readonly property real shownSpeed: trimming && panel.dragMode === "stretch" ? speed * length / Math.max(1, shownLength) : speed
    readonly property int shownRow: {
        if (!moving) return row
        if (isVideo !== panel.dragVideo) return row + panel.dragMirrorRows
        const target = row + panel.dragRows
        return isVideo ? Math.max(0, Math.min(panel.videoRows - 1, target))
                       : Math.max(panel.videoRows, Math.min(panel.tracks.length - 1, target))
    }
    readonly property real sourceFrames: sourceUs < 0 ? 1e12 : Math.floor(sourceUs * timeline.fps / 1e6 + 1e-6)
    readonly property real usPerFrame: 1e6 / timeline.fps
    readonly property bool modified: effectCount > 0 || keyframed
    required property bool offline
    readonly property bool atMediaStart: kind === "media" && sourceUs >= 0 && (reverse ? inPoint + length * speed >= sourceFrames - 0.5 : inPoint <= 0.5)
    readonly property bool atMediaEnd: kind === "media" && sourceUs >= 0 && (reverse ? inPoint <= 0.5 : inPoint + length * speed >= sourceFrames - 0.5)
    readonly property string ixmlName: !isVideo && kind === "media" && panel.clipPrefs.mediaShowIxml
                                       ? (mediaMeta.readsRevision, Ui.ixmlChannels(clipId, path, channelMode)) : ""
    readonly property string labelKind: kind === "title" ? "title" : kind === "sequence" ? "sequence" : kind === "adjustment" ? "adjustment"
                                        : kind !== "media" ? "video" : sourceUs < 0 ? "still" : !isVideo ? "audio" : link !== 0 ? "movie" : "video"
    readonly property int sequenceLabel: kind === "sequence" && panel.clipPrefs.sequenceLabel
                                         ? (mediaPool.revision, mediaPool.labelOf("sequence://" + sequenceId)) : -1
    readonly property int shownLabel: label >= 0 ? label : sequenceLabel >= 0 ? sequenceLabel : Style.defaultLabel(labelKind)
    readonly property color baseColor: Style.labelColor(shownLabel, kind === "title" ? Style.titleClip
                                                               : kind === "sequence" ? Style.sequenceClip
                                                               : isVideo ? Style.videoClip : Style.audioClip)
    readonly property bool audioLook: !isVideo && kind === "media" && !offline && shownLabel >= 0
    readonly property color audioTint: Qt.tint(Qt.lighter(baseColor, 2.3), Qt.rgba(0.82, 0.9, 0.86, 0.38))
    readonly property bool trackOff: isVideo ? trackInfo.hidden === true : trackInfo.muted === true
    readonly property bool near: clipId > 0 && (inGroup || trimming
                                 ? true
                                 : inView && panel.rowsShown.charAt(row) !== "0")
    x: near ? shownStart * panel.ppf : 0
    readonly property bool toNewTrack: moving && panel.dragZone === (isVideo ? 1 : 2)
    y: !near ? 0 : toNewTrack ? panel.newTrackRect(panel.dragZone).y : panel.rowY(shownRow) + 1; width: near ? Math.max(2, shownLength * panel.ppf) : 2
    height: !near ? 2 : toNewTrack ? panel.newTrackRect(panel.dragZone).height : panel.heightOf(shownRow) - 2
    z: !near ? 0 : moving || trimming ? 20 : hotEdges > 0 ? 3 : selected ? 2 : 1; visible: near
    property real markerMenuFrame: 0
    property real markerMenuAt: 0
    Loader {
        id: clipMarkerMenuLoader; active: false
        sourceComponent: PMenu {
            PMenuItem { text: qsTr("Go to Clip Marker"); onTriggered: program.seek(clipItem.markerMenuAt) }
            PMenuItem { text: qsTr("Clear Clip Marker"); onTriggered: timeline.removeClipMarker(clipItem.clipId, clipItem.markerMenuFrame) }
            PMenuItem {
                text: qsTr("Clear All Clip Markers")
                onTriggered: {
                    timeline.beginGesture()
                    for (const m of clipItem.clipMarkers.slice()) timeline.removeClipMarker(clipItem.clipId, m.frame)
                    timeline.endGesture()
                }
            }
        }
    }
    readonly property bool showsContent: visible && (inView || width >= 4)
    property bool holdContent: false
    onShowsContentChanged: if (showsContent) holdContent = true
    onClipIdChanged: { hotEdges = 0; if (clipId <= 0) holdContent = false }
    readonly property bool contentActive: showsContent || holdContent
    property bool made: false
    Component.onCompleted: made = true
    Connections {
        target: panel
        function onSweepContent() { if (!clipItem.showsContent) clipItem.holdContent = false }
    }
    readonly property real visLeft: !visible ? 0 : x >= panel.edgeLeft + 256 ? 0 : x + width <= panel.edgeLeft ? width
                                    : Math.min(width, Math.max(0, panel.viewLeft - x))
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
    readonly property bool transUnderName: showHeader && height >= 34
    readonly property real transTop: transUnderName ? 16 : 1
    readonly property real transHeight: Math.max(8, Math.min(22, height - transTop - 2))
    readonly property real nameHeadCover: transUnderName ? 0 : headCover
    readonly property real nameTailCover: transUnderName ? 0 : tailCover
    readonly property real headCover: near && transIn > 0 ? Math.min(width, (hasPrev ? transIn - transInLead : transIn) * panel.ppf) : 0
    readonly property real tailCover: near && transOut > 0 ? Math.min(width, (hasNext ? transOutLead : transOut) * panel.ppf) : 0
    readonly property real visRight: !visible ? 0 : x + width <= panel.edgeRight ? width : x >= panel.edgeRight + 256 ? visLeft
                                     : Math.max(visLeft, Math.min(width, panel.viewRight - x))
    Rectangle {
        id: body; anchors.fill: parent; radius: Math.min(3, theme.radius)
        color: !clipItem.near ? "transparent" : clipItem.offline ? (clipItem.selected ? Style.offlineClipSelected : Style.offlineClip)
               : !clipItem.isVideo && clipItem.shownLabel < 0 && clipItem.kind === "media"
               ? (clipItem.selected ? Style.audioClipSelected : Style.audioClip)
               : clipItem.audioLook ? (clipItem.selected ? Qt.lighter(clipItem.baseColor, 1.12) : clipItem.baseColor)
               : (clipItem.selected ? Qt.lighter(clipItem.baseColor, 1.18) : clipItem.baseColor)
        opacity: clipItem.trackOff || !clipItem.clipEnabled ? 0.35 : (clipItem.moving ? 0.8 : 1); border.width: clipItem.near && clipItem.selected ? 2 : 1
        border.color: !clipItem.near ? "transparent" : clipItem.selected ? "white" : Qt.darker(color, 1.5); clip: clipItem.contentActive
        Loader {
            id: bodyContent; anchors.fill: parent; active: clipItem.contentActive; asynchronous: clipItem.made
            sourceComponent: Component {
                Item {
                readonly property Item spectrogram: spectro
                Loader {
                    anchors.fill: parent; active: clipItem.trackInfo.locked === true || clipItem.trackInfo.frozen === true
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
                Item {
                    id: thumbs
                    readonly property string mode: panel.clipPrefs.thumbnails
                    readonly property bool shown: clipItem.visible && clipItem.isVideo && clipItem.kind === "media" && !clipItem.offline && clipItem.width > 30 && clipItem.height > 34 && mode !== "none"
                    readonly property real thumbHeight: parent.height - 18
                    readonly property real thumbWidth: Math.max(8, thumbHeight * 16 / 9)
                    readonly property int first: Math.floor(clipItem.visLeft / thumbWidth)
                    readonly property int last: Math.ceil(clipItem.visRight / thumbWidth)
                    function usAt(x) { return Math.round(clipItem.inUs + x / panel.ppf * clipItem.usPerFrame * clipItem.shownSpeed) }
                    function url(us) { return "image://thumb/" + us + "/" + encodeURIComponent(clipItem.path) }
                    visible: shown; anchors.fill: parent
                    Image {
                        visible: thumbs.mode !== "continuous"; x: clipItem.visLeft + 2; y: 16; height: thumbs.thumbHeight
                        width: Math.min(thumbs.thumbWidth, clipItem.visRight - clipItem.visLeft - 4); fillMode: Image.PreserveAspectCrop
                        horizontalAlignment: Image.AlignLeft; asynchronous: true; sourceSize.height: 72
                        source: thumbs.shown && thumbs.mode !== "continuous" ? thumbs.url(Math.round(clipItem.inUs)) : ""
                    }
                    Image {
                        visible: thumbs.mode === "headTail" && clipItem.width > thumbs.thumbWidth * 2 + 8; x: clipItem.width - width - 2; y: 16
                        height: thumbs.thumbHeight; width: thumbs.thumbWidth; fillMode: Image.PreserveAspectCrop; asynchronous: true; sourceSize.height: 72
                        source: visible ? "image://thumb/k" + thumbs.usAt(clipItem.width - 1) + "/" + encodeURIComponent(clipItem.path) : ""
                    }
                    Repeater {
                        model: thumbs.shown && thumbs.mode === "continuous" ? Math.max(0, Math.min(200, thumbs.last - thumbs.first)) : 0
                        Image {
                            required property int index
                            readonly property real leftX: (thumbs.first + index) * thumbs.thumbWidth
                            x: leftX; y: 16; height: thumbs.thumbHeight; width: Math.min(thumbs.thumbWidth, clipItem.width - leftX)
                            fillMode: Image.PreserveAspectCrop; horizontalAlignment: Image.AlignLeft; asynchronous: true; sourceSize.height: 72
                            source: "image://thumb/k" + Math.round(thumbs.usAt(leftX) / 1e5) * 1e5 + "/" + encodeURIComponent(clipItem.path)
                        }
                    }
                }
                Rectangle {
            visible: !clipItem.isVideo && clipItem.kind === "media" && !clipItem.offline && clipItem.shownLabel < 0 && panel.clipPrefs.waveforms
                    x: 1; y: clipItem.headerHeight; width: parent.width - 2; height: parent.height - clipItem.headerHeight - 1
                    color: clipItem.selected ? Style.audioLaneSelected : Style.audioLane
                }
                Spectrogram {
                    id: spectro
                    readonly property string view: panel.clipPrefs.audioView
            visible: view !== "waveform" && !clipItem.isVideo && clipItem.kind === "media" && !clipItem.offline && panel.clipPrefs.waveforms
                    x: visible ? clipItem.visLeft : 0; y: clipItem.headerHeight; width: visible ? clipItem.visRight - clipItem.visLeft : 0
                    height: (clipItem.height - clipItem.headerHeight - 2) / (view === "multi" ? 2 : 1); path: visible ? clipItem.path : ""
                    startUs: visible ? clipItem.shownInUs + clipItem.visLeft / panel.ppf * clipItem.usPerFrame * clipItem.shownSpeed : 0
                    endUs: visible ? clipItem.shownInUs + clipItem.visRight / panel.ppf * clipItem.usPerFrame * clipItem.shownSpeed : 0
                    scale: panel.clipPrefs.spectrogramScale; scheme: panel.clipPrefs.spectrogramScheme; gainDb: panel.clipPrefs.spectrogramGain
                    rangeDb: panel.clipPrefs.spectrogramRange; minHz: panel.clipPrefs.spectrogramMinHz; maxHz: panel.clipPrefs.spectrogramMaxHz
                    fftSize: panel.clipPrefs.spectrogramSize
                }
                Repeater {
                    model: clipItem.splitChannels ? 2 : 1
                    Waveform {
                        id: wave
                        required property int index
                        readonly property bool multiView: spectro.view === "multi"
                        readonly property real laneTop: multiView ? spectro.height : 0
                        readonly property real laneHeight: (clipItem.height - clipItem.headerHeight - 2 - laneTop) / (clipItem.splitChannels ? 2 : 1)
                visible: spectro.view !== "spectrogram" && !clipItem.isVideo && clipItem.kind === "media" && !clipItem.offline && panel.clipPrefs.waveforms
                        x: visible ? clipItem.visLeft : 0; y: clipItem.headerHeight + laneTop + index * laneHeight
                        width: visible ? clipItem.visRight - clipItem.visLeft : 0; height: laneHeight - (clipItem.splitChannels && index === 0 ? 1 : 0)
                        channel: !clipItem.splitChannels ? -1 : clipItem.channelMode === 4 ? 1 - index : index
                        path: clipItem.isVideo || clipItem.kind !== "media" ? "" : clipItem.path
                        startUs: visible ? clipItem.shownInUs + clipItem.visLeft / panel.ppf * clipItem.usPerFrame * clipItem.shownSpeed : 0
                        endUs: visible ? clipItem.shownInUs + clipItem.visRight / panel.ppf * clipItem.usPerFrame * clipItem.shownSpeed : 0
                        gain: panel.clipPrefs.dynamicWaveforms ? Math.pow(10, clipItem.volume / 20) : 1; rectified: panel.clipPrefs.rectified
                        logarithmic: panel.clipPrefs.logWaveforms; showClipping: panel.clipPrefs.showClipping
                        color: clipItem.selected && clipItem.audioLook ? "#d4d4d4"
                             : clipItem.shownLabel >= 0 && panel.clipPrefs.waveformLabelColor ? clipItem.audioTint
                             : clipItem.shownLabel >= 0 ? "#bdbdbd"
                             : clipItem.selected ? Style.waveformSelected : Style.waveform
                    Rectangle {
                        visible: clipItem.splitChannels && wave.index === 0; anchors.bottom: parent.bottom; anchors.bottomMargin: -1; x: -wave.x
                        width: clipItem.width; height: 1; color: Qt.rgba(1, 1, 1, 0.28)
                    }
                    Rectangle {
                        visible: clipItem.splitChannels && panel.clipPrefs.channelLabels; x: 2; y: wave.height - height - 2; width: 12; height: 12; radius: 2
                        color: Qt.rgba(0, 0, 0, 0.45)
                        Text {
                            anchors.centerIn: parent; text: wave.index === 0 ? "L" : "R"; color: "white"; font.family: Style.font; font.pixelSize: Style.small - 1
                            font.weight: Font.DemiBold
                        }
                    }
                }
                }
                Row {
                    x: Math.max(clipItem.visLeft, clipItem.nameHeadCover) + 5; y: 1; spacing: 4; visible: clipItem.showHeader
                    Item { width: 1; height: 1 }
                    Rectangle {
                        visible: clipItem.syncOffset !== 0 && panel.clipPrefs.outOfSync; anchors.verticalCenter: parent.verticalCenter
                        width: syncText.implicitWidth + 6; height: 12; radius: 2; color: Style.syncBadge
                        Text {
                            id: syncText; anchors.centerIn: parent; text: (clipItem.syncOffset > 0 ? "+" : "") + clipItem.syncOffset; color: "white"
                            font.pixelSize: 9; font.bold: true
                            font.features: { "tnum": 1 }
                        }
                    }
                    Text {
                        id: clipName; leftPadding: clipItem.audioLook ? 5 : 0; rightPadding: clipItem.audioLook ? 6 : 0
                        Rectangle {
                            visible: clipItem.audioLook && parent.visible && parent.text !== ""; z: -1; y: -1; width: Math.min(parent.width, parent.implicitWidth)
                            height: parent.height + 1; radius: 2; color: clipItem.audioTint
                        }
                        text: (panel.clipPrefs.sourceNames ? clipItem.sourceName : clipItem.name)
                              + (clipItem.kind === "media" && clipItem.link !== 0 ? (clipItem.isVideo ? " [V]" : " [A]") : "")
                              + (Math.abs(clipItem.shownSpeed - 1) > 1e-6 || clipItem.reverse
                                 ? " [" + (clipItem.reverse ? "-" : "") + Math.round(clipItem.shownSpeed * 100) + "%]" : "")
                              + (clipItem.ixmlName !== "" ? " · " + clipItem.ixmlName : "")
                        color: clipItem.audioLook ? Style.clipNameDark : Style.clipNameLight; font.pixelSize: Style.body; font.weight: Font.Medium
                font.underline: clipItem.link !== 0
                        width: Math.max(0, Math.min(implicitWidth, Math.min(clipItem.visRight, clipItem.width - clipItem.nameTailCover) - Math.max(clipItem.visLeft, clipItem.nameHeadCover) - 30 - (clipItem.syncOffset !== 0 ? 40 : 0)))
                        visible: clipItem.isVideo || clipItem.kind !== "media" ? panel.clipPrefs.showNames : panel.clipPrefs.audioNames; elide: Text.ElideRight
                    }
                }
                Row {
                    id: badges
                    visible: clipItem.showHeader && Math.min(clipItem.visRight, clipItem.width - clipItem.nameTailCover) - Math.max(clipItem.visLeft, clipItem.nameHeadCover) > 34
                    x: Math.min(clipItem.visRight, clipItem.width - clipItem.nameTailCover) - width - 5; y: 2; height: 11; spacing: 4
                    Rectangle {
                        objectName: "proxyBadge"; visible: panel.clipPrefs.proxyBadges && clipItem.kind === "media"
                                 && clipItem.visRight - clipItem.visLeft > 74
                                 && (proxies.revision, proxies.proxyFile(clipItem.path) !== "")
                        width: 11; height: 11; radius: 2; color: Qt.rgba(1, 1, 1, 0.85)
                        Text { anchors.centerIn: parent; text: "P"; font.family: Style.font; font.pixelSize: 9; font.bold: true; color: "#1c1c1c" }
                    }
                    Icon {
                        objectName: "soundBadge"; hostWindow: panel.hostWindow; visible: clipItem.soundType !== "" && clipItem.visRight - clipItem.visLeft > 56
                                 && panel.clipPrefs.soundBadges
                        anchors.verticalCenter: parent.verticalCenter; size: 13
                        name: ({ dialogue: "soundDialogue", music: "soundMusic", sfx: "soundSfx", ambience: "soundAmbience" })[clipItem.soundType] || ""
                        color: Qt.rgba(1, 1, 1, 0.85)
                    }
                    Rectangle {
                        id: fxBadge; objectName: "fxBadge"
                        Component.onCompleted: clipItem.badgeItem = fxBadge
                        visible: panel.clipPrefs.fxBadges; width: 15; height: 11; radius: 2
                readonly property int lit: clipItem.fxState & 3
                color: ["transparent", Style.fxBadge[0], Style.fxBadge[1], Style.fxBadge[2]][lit]
                        border.color: clipItem.keyframed ? "white" : "transparent"
                        Text {
                            anchors.centerIn: parent; text: "fx"; font.pixelSize: 10; font.italic: true; font.bold: true
                    color: fxBadge.lit ? "#1c1c1c" : Qt.rgba(1, 1, 1, 0.55)
                }
                Rectangle {
                    objectName: "fxMasterLine"; visible: (clipItem.fxState & 4) !== 0; anchors.top: parent.bottom; width: parent.width; height: 2
                    color: Style.masterLine
                        }
                    }
                }
        Text {
            objectName: "offlineText"; visible: clipItem.offline && clipItem.visRight - clipItem.visLeft > 60 && clipItem.height > 24
            x: clipItem.visLeft + (clipItem.visRight - clipItem.visLeft - width) / 2; y: clipItem.headerHeight + (parent.height - clipItem.headerHeight - height) / 2
            text: qsTr("Media Offline"); color: "white"; font.family: Style.font; font.pixelSize: Style.small; font.bold: true
        }
        Rectangle {
            objectName: "mediaStartMark"; visible: clipItem.atMediaStart && clipItem.width > 16; x: -5; y: -5; width: 10; height: 10; rotation: 45
            color: Qt.rgba(1, 1, 1, 0.7)
        }
        Rectangle {
            objectName: "mediaEndMark"; visible: clipItem.atMediaEnd && clipItem.width > 16; x: parent.width - 5; y: -5; width: 10; height: 10; rotation: 45
            color: Qt.rgba(1, 1, 1, 0.7)
        }
                Repeater {
                    model: panel.clipPrefs.duplicateFrames ? clipItem.duplicates : []
                    Rectangle {
                        required property var modelData
                        x: modelData.from * clipItem.width; width: Math.max(2, (modelData.to - modelData.from) * clipItem.width); y: parent.height - 5; height: 4
                        color: Style.duplicateColors[modelData.color % 10]
                    }
                }
                Repeater {
                    model: panel.clipPrefs.clipMarkers ? clipItem.clipMarkers : []
                    Item {
                        id: clipMarker
                        required property var modelData
                        x: modelData.x * clipItem.width - 4; y: 1; width: 8; height: 10
                        Rectangle { width: 8; height: 6; color: Style.markerColor(clipMarker.modelData.color) }
                        Rectangle { x: 3.5; y: 6; width: 1; height: 4; color: Style.markerColor(clipMarker.modelData.color) }
                        MouseArea {
                            id: clipMarkerMouse; anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.LeftButton | Qt.RightButton
                            onClicked: (event) => {
                                if (event.button === Qt.RightButton) {
                                    clipItem.markerMenuFrame = clipMarker.modelData.frame
                                    clipItem.markerMenuAt = Math.round(clipItem.start + clipMarker.modelData.x * clipItem.length)
                                    clipMarkerMenuLoader.active = true
                                    clipMarkerMenuLoader.item.popup()
                                } else { program.seek(Math.round(clipItem.start + clipMarker.modelData.x * clipItem.length)) }
                            }
                        }
                        Loader {
                            active: clipMarkerMouse.containsMouse
                            sourceComponent: PTip {
                                visible: clipMarkerMouse.containsMouse; text: (clipMarker.modelData.name || qsTr("Clip Marker")) + "  "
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
    Loader {
        active: clipItem.contentActive && clipItem.throughEdit && panel.clipPrefs.throughEdits; x: -1; z: 6
        sourceComponent: Component {
            Item {
                width: 2; height: clipItem.height
                Column {
                    y: 2; spacing: 2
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
        anchors.fill: parent; enabled: Ui.tool !== "hand"; hoverEnabled: true; preventStealing: true
        readonly property string cursorTool: Ui.tool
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
        property point penFrom
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        property real markerDrag: -1
        property bool markerMoved: false
        function markerAt(x, y) {
            if (y > 12 || !(typeof prefs === "undefined" || prefs.timelineClipMarkers)) return null
            for (const m of clipItem.clipMarkers)
                if (Math.abs(x - m.x * clipItem.width) <= 5) return m
            return null
        }
        onPressed: (event) => {
            panel.dragCancelled = false
            Ui.selectedTransition = null
            const badge = clipItem.badgeItem
            if (event.button === Qt.LeftButton && badge && badge.visible && Ui.tool === "select") {
                const b = badge.mapFromItem(bodyMouse, event.x, event.y)
                if (b.x >= -2 && b.y >= -2 && b.x <= badge.width + 2 && b.y <= badge.height + 2) {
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
                    markerDrag = marker.frame
                    markerMoved = false
                    pressAt = mapToItem(clipItem.parent, event.x, event.y)
                }
                return
            }
            if (event.button === Qt.RightButton) {
                Ui.activePanel = "timeline"
                if (!clipItem.selected) timeline.select(clipItem.clipId, false)
                panel.openClipMenu(clipItem.clipId, clipItem.syncOffset)
                return
            }
            Ui.activePanel = "timeline"
            Ui.activeMonitor = "program"
            pressAt = mapToItem(clipItem.parent, event.x, event.y)
            dragging = false
            const shift = (event.modifiers & Qt.ShiftModifier) !== 0
            if (Ui.tool === "razor") {
                const frame = panel.razorFrame(pressAt.x)
                if (shift) {
                    timeline.clearSelection()
                    timeline.splitAt(frame, true)
                } else if (event.modifiers & Qt.AltModifier) {
                    timeline.splitClipOnly(clipItem.clipId, frame)
                } else { timeline.splitClip(clipItem.clipId, frame) }
                return
            }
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
                penFrom = Qt.point(event.x, event.y)
                return
            }
            if (Ui.selectedKeys.some(k => k.band))
                Ui.selectedKeys = []
            Ui.selectedEdits = []
            if (event.modifiers & Qt.AltModifier)
                timeline.selectSingle(clipItem.clipId, shift)
            else if (!clipItem.selected || shift) timeline.select(clipItem.clipId, shift)
            panel.dragIds = timeline.dragGroup(clipItem.clipId)
            panel.dragVideo = clipItem.isVideo
            panel.dragRearrange = (event.modifiers & Qt.ControlModifier) !== 0 && (event.modifiers & Qt.AltModifier) !== 0
        }
        property int lastModifiers: 0
        function redrag() {
            const q = mapFromItem(null, panel.dragScenePoint.x, panel.dragScenePoint.y)
            move({ x: q.x, y: q.y, modifiers: lastModifiers })
        }
        onPositionChanged: (event) => { move(event) }
        function move(event) {
            const p = mapToItem(clipItem.parent, event.x, event.y)
            if (Ui.tool === "razor") panel.razorX = panel.razorFrame(p.x) * panel.ppf
            if (!pressed || Ui.tool === "razor" || panel.dragCancelled) return
            lastModifiers = event.modifiers
            if (dragging && markerDrag < 0) panel.noteDragPointer(bodyMouse, event.x, event.y, redrag)
            if (markerDrag >= 0) {
                if (!markerMoved && Math.abs(p.x - pressAt.x) < 3) return
                if (!markerMoved) {
                    markerMoved = true
                    timeline.beginGesture()
                }
                const to = Math.round(p.x / panel.ppf)
                const moved = timeline.moveClipMarker(clipItem.clipId, markerDrag, to)
                if (moved >= 0) markerDrag = moved
                panel.hint = timeline.timecode(Math.max(clipItem.start, Math.min(clipItem.start + clipItem.length - 1, to)))
                return
            }
            const dx = p.x - pressAt.x, dy = p.y - pressAt.y
            if (!dragging && Math.abs(dx) < 4 && Math.abs(dy) < 4) return
            dragging = true
            if (Ui.tool === "spectralRepair") {
                const spectro = bodyContent.item ? bodyContent.item.spectrogram : null
                if (!spectro || !spectro.visible || clipItem.isVideo) return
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
                const f = Math.round(dx / panel.ppf)
                panel.dragMode = "slide"
                panel.dragFrames = f
                Ui.slipPreview = { clipId: clipItem.clipId, frames: f, slide: true }
                panel.showHint(qsTr("Slide %1").arg(panel.signedTimecode(f)), clipItem, event.x, event.y)
                return
            }
            if (Ui.tool === "slip") {
                if (clipItem.sourceFrames > 0 && clipItem.sourceFrames - clipItem.length <= 0) {
                    panel.showHint(qsTr("Can't slip: the clip already uses all of its media. Trim it first."), clipItem, event.x, event.y)
                    return
                }
                const f = Math.max(-clipItem.inPoint, Math.min(clipItem.sourceFrames - clipItem.inPoint - clipItem.length, -Math.round(dx / panel.ppf)))
                panel.dragMode = "slip"
                panel.dragFrames = f
                Ui.slipPreview = { clipId: clipItem.clipId, frames: f, slide: false }
                panel.showHint(qsTr("Slip %1 · In %2").arg(panel.signedTimecode(f)).arg(timeline.timecode(clipItem.inPoint + f)), clipItem, event.x, event.y)
                return
            }
            if (Ui.tool !== "select" && Ui.tool !== "trackForward" && Ui.tool !== "trackBackward") return
            let f = Math.round(dx / panel.ppf)
            if (Ui.snapping) {
                const snappedStart = panel.snap(clipItem.start + f, panel.dragIds)
                if (snappedStart !== clipItem.start + f)
                    f = snappedStart - clipItem.start
                else
                    f = panel.snap(clipItem.start + clipItem.length + f, panel.dragIds) - clipItem.start - clipItem.length
            }
            const shifted = (event.modifiers & Qt.ShiftModifier) !== 0
            const upDown = shifted && Math.abs(dy) > Math.abs(dx)
            if (upDown) f = 0
            f = Math.max(f, -clipItem.start)
            panel.dragMode = "move"
            panel.dragFrames = f
            panel.dragCopy = !panel.dragRearrange && (event.modifiers & Qt.AltModifier) !== 0
            panel.dragInsert = panel.dragRearrange || (event.modifiers & Qt.ControlModifier) !== 0
            const pinned = shifted && !upDown
            panel.dragRows = pinned ? 0 : panel.rowAt(panel.rowY(clipItem.row) + panel.heightOf(clipItem.row) / 2 + dy) - clipItem.row
            if (!pinned && !panel.dragInsert && !panel.dragCopy) panel.followDragEdge(p.y)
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
            if (event.button === Qt.RightButton) return
            if (panel.dragCancelled) {
                panel.dragCancelled = false
                penMarquee.visible = false
                dragging = false
                return
            }
            if (markerDrag >= 0) {
                if (markerMoved) timeline.endGesture()
                markerDrag = -1
                markerMoved = false
                panel.hint = ""
                return
            }
            if (Ui.tool === "spectralRepair") {
                const shown = penMarquee.visible && penMarquee.width > 2 && penMarquee.height > 2
                penMarquee.visible = false
                if (clipItem.isVideo) return
                const spectro = bodyContent.item ? bodyContent.item.spectrogram : null
                if (!spectro || !spectro.visible) {
                    Ui.toast(qsTr("Spectral Repair works on the spectrogram: set the audio view to Spectrogram or Multi-view."))
                    return
                }
                if (!shown) return
                const r = mapToItem(spectro, penMarquee.x, penMarquee.y)
                const secOf = x => x / panel.ppf * clipItem.usPerFrame / 1e6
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
                    const r = mapToItem(rubber, penMarquee.x, penMarquee.y)
                    const picked = rubber.keys.filter(k => {
                        const kx = k.x * rubber.width, ky = (1 - k.y) * rubber.height
                        return kx >= r.x && kx <= r.x + penMarquee.width && ky >= r.y && ky <= r.y + penMarquee.height
                    }).map(k => rubber.entry(k))
                    const keep = (event.modifiers & Qt.ShiftModifier) ? Ui.selectedKeys.filter(k => k.band) : []
                    Ui.selectedKeys = keep.concat(picked)
                } else { panel.addBandKey(clipItem, pressAt.x, event.y) }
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
                else if (mode === "slide" && frames !== 0) timeline.slideClip(clipItem.clipId, frames)
            } else {
                panel.resetDrag()
                if (Ui.tool === "select" && !(event.modifiers & Qt.ShiftModifier) && timeline.selection.length > timeline.dragGroup(clipItem.clipId).length)
                    timeline.select(clipItem.clipId, false)
            }
            dragging = false
        }
        onCanceled: {
            panel.resetDrag()
            dragging = false
            if (markerDrag >= 0 && markerMoved) timeline.endGesture()
            markerDrag = -1
            markerMoved = false
            penMarquee.visible = false
            badgePress = false
            panel.hint = ""
        }
        onExited: {
            if (Ui.tool === "razor") panel.razorX = -1
            if (!pressed)
                Ui.statusHint = ""
        }
        onEntered: if (Ui.tool === "select") Ui.statusHint = qsTr("Click to select, or drag to move clip. Use Shift, Alt, and Ctrl for other options.")
        onDoubleClicked: (mouse) => {
            const marker = Ui.tool === "select" ? markerAt(mouse.x, mouse.y) : null
            if (marker) {
                Ui.clipMarkerEditRequested(clipItem.clipId, marker.frame)
                return
            }
            if (clipItem.kind === "leader") {
                Ui.leaderEditRequested(clipItem.clipId)
                return
            }
            if (clipItem.kind === "sequence" && !(mouse.modifiers & Qt.ControlModifier)) {
                timeline.openSequence(parseInt(String(clipItem.path).substring(11)))
                return
            }
            win.openClipInSource(clipItem.clipId)
        }
    }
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
    Loader {
        active: bodyMouse.containsMouse
        sourceComponent: PTip {
            objectName: "clipTip"; atPointer: true; visible: bodyMouse.containsMouse && !bodyMouse.pressed && !bodyMouse.dragging && Ui.tool === "select"
            text: visible ? clipItem.tipText() : ""
        }
    }
    Item {
        id: rubber; x: 0; y: 14; width: parent.width; height: parent.height - 16
        visible: ((clipItem.isVideo ? panel.clipPrefs.bands : panel.clipPrefs.audioBands) || clipItem.height >= 60
                  || clipItem.trackInfo.keyframes === "timeRemap")
                 && clipItem.height >= 26 && clipItem.showsContent && clipItem.kind !== "adjustment"
                 && clipItem.trackInfo.keyframes !== "none" && clipItem.trackInfo.keyframes !== "track" && clipItem.trackInfo.keyframes !== "trackPan"
        z: 5
        readonly property var keys: clipItem.band && clipItem.band.keys ? clipItem.band.keys : []
        property var menuKey: null
        Loader {
            id: bandKeyMenuLoader; active: false
            sourceComponent: PMenu {
                id: bandKeyMenu; objectName: "bandKeyMenu"
                readonly property var targets: Ui.selectedKeys.filter(k => k.band && k.clipId === clipItem.clipId)
                function set(kind) {
                    timeline.beginGesture()
                    for (const k of targets) timeline.setKeyInterpolation(clipItem.clipId, clipItem.band.effect, clipItem.band.key, k.frame, kind)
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
                    objectName: "bandKeyDelete"; text: qsTr("Delete")
                    onTriggered: timeline.deleteKeys(clipItem.clipId, bandKeyMenu.targets.map(k => ({ index: clipItem.band.effect, key: clipItem.band.key, frame: k.frame })))
                }
            }
        }
        readonly property real level: clipItem.band ? clipItem.band.level : 1
        function shapeAt(a, b, t) {
            if (a.interpolation === 1) return 0
            const outCurved = a.interpolation >= 2, inCurved = b.interpolation >= 2
            if (!outCurved && !inCurved) return t
            if (outCurved && inCurved) return t * t * (3 - 2 * t)
            return outCurved ? 1 - (1 - t) * (1 - t) : t * t
        }
        property var curve: null
        function lineAt(fx) {
            if (keys.length === 0) return level
            if (curve && curve.ys && curve.ys.length > 1) {
                const ys = curve.ys
                const f = Math.max(0, Math.min(1, fx)) * (ys.length - 1)
                const i = Math.min(ys.length - 2, Math.floor(f))
                return ys[i] + (ys[i + 1] - ys[i]) * (f - i)
            }
            if (fx <= keys[0].x) return keys[0].y
            for (let i = 0; i + 1 < keys.length; ++i)
                if (fx <= keys[i + 1].x) {
                    const t = (fx - keys[i].x) / Math.max(1e-6, keys[i + 1].x - keys[i].x)
                    return keys[i].y + (keys[i + 1].y - keys[i].y) * shapeAt(keys[i], keys[i + 1], t)
                }
            return keys[keys.length - 1].y
        }
        function repaint() {
            if (keys.length > 0 || curve !== null)
                Qt.callLater(redraw)
        }
        function redraw() {
            curve = keys.length > 0 && visible && clipItem.band
                    ? timeline.bandCurve(clipItem.clipId, Math.max(8, Math.min(1024, Math.round(width / 3)))) : null
            if (lineLoader.item) lineLoader.item.requestPaint()
        }
        onVisibleChanged: if (visible) repaint()
        function label(v) {
            const kind = clipItem.band ? clipItem.band.kind : ""
            if (kind === "speed") return Math.round(Math.pow(10, Math.max(0, Math.min(1, v)) * 3)) + "%"
            return clipItem.isVideo ? Math.round(v * 100) + "%" : (v * 75 - 60).toFixed(1) + " dB"
        }
        function entry(k) { return { clipId: clipItem.clipId, index: clipItem.band.effect, key: clipItem.band.key, frame: k.frame, band: true } }
        function picked(k) { return Ui.isKeySelected(clipItem.clipId, clipItem.band.effect, clipItem.band.key, k.frame) }
        property bool grouping: false
        property real groupShift: 0
        property real groupDy: 0
        onKeysChanged: repaint()
        onLevelChanged: repaint()
        onWidthChanged: if (!panel.zooming) repaint()
        onHeightChanged: repaint()
        Connections {
            target: panel; enabled: lineLoader.active
            function onZoomingChanged() { if (!panel.zooming) rubber.repaint() }
        }
        Rectangle {
            visible: rubber.keys.length === 0; width: parent.width; height: 1; y: Math.round((1 - rubber.level) * parent.height)
            color: clipItem.isVideo ? Style.rubberBandVideo : Style.rubberBandAudio
        }
        Loader {
            id: lineLoader; anchors.fill: parent; active: rubber.visible && rubber.keys.length > 0
            sourceComponent: Component {
            Item {
            id: lineBox
            property real paintWidth: 0
            onWidthChanged: if (!panel.zooming || paintWidth <= 0) paintWidth = width
            Connections {
                target: panel
                function onZoomingChanged() { if (!panel.zooming) lineBox.paintWidth = lineBox.width }
            }
            function requestPaint() { line.requestPaint() }
            Canvas {
            id: line; width: lineBox.paintWidth; height: lineBox.height
            transform: Scale { xScale: line.width > 0 ? lineBox.width / line.width : 1 }
            Component.onCompleted: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                ctx.strokeStyle = clipItem.isVideo ? Style.rubberBandVideo : Style.rubberBandAudioLine
                ctx.lineWidth = 1
                ctx.beginPath()
                const k = rubber.keys
                const ys = rubber.curve && rubber.curve.ys ? rubber.curve.ys : null
                if (k.length > 0 && ys && ys.length > 1) {
                    ctx.moveTo(0, (1 - ys[0]) * height)
                    for (let i = 1; i < ys.length; ++i) ctx.lineTo(i / (ys.length - 1) * width, (1 - ys[i]) * height)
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
        HoverHandler {
            id: bandHover
            cursorShape: bandMouse.onLine ? (Ui.tool === "pen" || (point.modifiers & Qt.ControlModifier) ? Qt.CrossCursor : Qt.SizeVerCursor) : undefined
            onPointChanged: bandMouse.onLine = hovered && (Ui.tool === "select" || Ui.tool === "pen")
                                               && point.position.x > bandMouse.edgeZone && point.position.x < rubber.width - bandMouse.edgeZone
                                               && Math.abs(point.position.y - (1 - rubber.lineAt(point.position.x / rubber.width)) * rubber.height) < 4
            onHoveredChanged: if (!hovered) bandMouse.onLine = false
        }
        Loader {
            active: bandMouse.onLine && !bandMouse.pressed
            sourceComponent: PTip {
                objectName: "bandTip"; visible: true; delay: 300
                readonly property string what: clipItem.band && clipItem.band.kind === "speed" ? qsTr("Speed")
                                               : clipItem.isVideo ? qsTr("Opacity") : qsTr("Volume")
                text: what + ": " + rubber.label(rubber.lineAt(bandHover.point.position.x / Math.max(1, rubber.width)))
            }
        }
        MouseArea {
            id: bandMouse; anchors.fill: parent; preventStealing: true
            property bool onLine: false
            property real startY
            property real startLevel
            readonly property real edgeZone: Math.min(8, width / 4)
            function near(event) {
                return event.x > edgeZone && event.x < width - edgeZone
                       && Math.abs(event.y - (1 - rubber.lineAt(event.x / width)) * height) < 4
            }
            property var segment: []
            onPositionChanged: (event) => {
                if (!pressed) return
                if (rubber.keys.length > 0) {
                    if (segment.length === 0) return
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
                    if (after > 0 && keys[after - 1].half) seg = keys[after - 1].half === "left" ? []
                            : keys[after].half === "left" ? seg : [keys[after - 1]]
                    segment = seg.map(k => ({ time: k.time, y: k.y }))
                    if (segment.length > 0) timeline.beginGesture()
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
        readonly property var handleKeys: {
            if (!curve || !curve.keys || grouping || !Ui.selectedKeys.some(k => k.band && k.clipId === clipItem.clipId)) return []
            return curve.keys.filter(k => k.handles && picked(k))
        }
        Repeater {
            model: rubber.handleKeys.length * 2
            Item {
                id: handle; objectName: "bandHandle"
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
                Rectangle {
                    x: handle.kx; y: handle.ky; width: Math.hypot(handle.hx - handle.kx, handle.hy - handle.ky); height: 1; transformOrigin: Item.TopLeft
                    rotation: Math.atan2(handle.hy - handle.ky, handle.hx - handle.kx) * 180 / Math.PI; color: Style.accent; antialiasing: true
                }
                Rectangle {
                    objectName: "bandHandleDot"; x: handle.hx - 3.5; y: handle.hy - 3.5; width: 7; height: 7; radius: 3.5
                    color: handleMouse.pressed ? "white" : Style.accent; border.color: "#202020"
                    MouseArea {
                        id: handleMouse; anchors.fill: parent; anchors.margins: -3; cursorShape: Qt.SizeAllCursor
                        MoveCursor {}
                        preventStealing: true
                        property real keyFrame
                        onPressed: {
                            Ui.activePanel = "timeline"
                            keyFrame = handle.key.frame
                            timeline.beginGesture()
                        }
                        onPositionChanged: (event) => {
                            if (!pressed) return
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
        Repeater {
            model: rubber.keys
            Rectangle {
                id: dot; objectName: "bandKey"
                required property var modelData
                required property int index
                readonly property bool shifted: rubber.grouping && picked
                x: (modelData.x + (shifted ? rubber.groupShift / Math.max(1, clipItem.length) : 0)) * rubber.width - 3.5
                y: (1 - Math.max(0, Math.min(1, modelData.y + (shifted ? rubber.groupDy : 0)))) * rubber.height - 3.5; width: 7; height: 7
                readonly property bool picked: rubber.picked(modelData)
                readonly property string shape: modelData.half === "left" ? "kfSpeedLeft"
                                              : modelData.half === "right" ? "kfSpeedRight"
                                              : modelData.half === "whole" ? "kfLinear"
                                              : ["kfLinear", "kfHold", "kfBezier", "kfBezier", "kfBezier", "kfAuto", "kfBezier"][modelData.interpolation] || "kfLinear"
                color: "transparent"
                Icon {
                    anchors.centerIn: parent; hostWindow: panel.hostWindow; name: dot.shape + "Edge"; size: dotHover.hovered || dotMouse.pressed ? 13 : 11
                    color: "#161616"
                }
                Icon {
                    anchors.centerIn: parent; hostWindow: panel.hostWindow; name: dot.shape; size: dotHover.hovered || dotMouse.pressed ? 13 : 11
                    color: dotMouse.pressed || dot.picked ? Style.accent : dotHover.hovered ? "#ffffff" : Style.gray(0.9)
                }
                HoverHandler { id: dotHover }
                MouseArea {
                    id: dotMouse; anchors.fill: parent; anchors.margins: -3; cursorShape: Qt.SizeAllCursor
                    MoveCursor {}
                    preventStealing: true
                    property real fromFrame
                    property point press
                    property real startX
                    property real startY
                    property var group: []
                    property bool speedDrag: false
                    property bool speedWhole: false
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onPressed: (event) => {
                        Ui.activePanel = "timeline"
                        if (event.button === Qt.RightButton) {
                            if (!dot.picked)
                                Ui.selectedKeys = [rubber.entry(dot.modelData)]
                            rubber.menuKey = dot.modelData
                            bandKeyMenuLoader.active = true
                            bandKeyMenuLoader.item.popup()
                            return
                        }
                        if (event.modifiers & Qt.ShiftModifier) {
                            const e = rubber.entry(dot.modelData)
                            Ui.selectedKeys = dot.picked ? Ui.selectedKeys.filter(k => !(k.band && k.clipId === e.clipId && Math.abs(k.frame - e.frame) < 0.5))
                                                         : Ui.selectedKeys.filter(k => k.band).concat([e])
                            group = []
                            return
                        }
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
                        if (!pressed || (event.modifiers & Qt.ControlModifier)) return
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
                            let mx = p.x - press.x, my = p.y - press.y
                            if (event.modifiers & Qt.ShiftModifier) {
                                if (Math.abs(mx) >= Math.abs(my)) my = 0
                                else mx = 0
                            }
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
                                timeline.dragSpeedKey(clipItem.clipId, dot.modelData.time, dot.modelData.frame + shift, speedWhole)
                                Ui.selectedKeys = []
                            }
                            return
                        }
                        if (rubber.grouping) {
                            const shift = rubber.groupShift, dy = rubber.groupDy
                            const moves = group.slice().sort((a, b) => shift > 0 ? b.from - a.from : a.from - b.from)
                            rubber.grouping = false
                            rubber.groupShift = 0
                            rubber.groupDy = 0
                            panel.moveBandKeys(clipItem.clipId, clipItem.band.effect, clipItem.band.key, moves, shift, dy)
                        } else if (group.length === 1) {
                            Ui.selectedKeys = [rubber.entry(dot.modelData)]
                        }
                    }
                }
            }
        }
    }
    Rectangle { id: penMarquee; visible: false; z: 6; color: Qt.rgba(1, 1, 1, 0.12); border.color: "white"; border.width: 1 }
    property int transitionDropSide: 0
    Rectangle {
        objectName: "transitionDropHint"; visible: clipItem.transitionDropSide !== 0; z: 40
        readonly property real span: !visible ? 0 : Math.min(clipItem.width, Math.max(12, Ui.transitionFrames(clipItem.isVideo) * panel.ppf
                                                                          / ((clipItem.transitionDropSide === 1 ? clipItem.hasPrev : clipItem.hasNext) ? 2 : 1)))
        x: clipItem.transitionDropSide === 1 ? 0 : clipItem.width - span; width: span; height: clipItem.height; radius: 4; color: Qt.alpha(Style.accent, 0.32)
        border.color: Style.accent; border.width: 2
        Text {
            anchors.centerIn: parent; visible: parent.width > 44; text: Ui.dragMedia && Ui.dragMedia.transition ? (Ui.dragMedia.name || "") : ""; color: "white"
            font.pixelSize: 10; font.weight: Font.DemiBold; elide: Text.ElideRight; width: Math.min(implicitWidth, parent.width - 8)
        }
    }
    DropArea {
        anchors.fill: parent; keys: ["a1edit/effect"]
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
            if (!effect) return
            if (effect.isTextStyle) {
                const layers = (timeline.clip(clipItem.clipId).effects || []).filter(e => e.type === "text").map(e => e.index)
                if (layers.length > 0) timeline.setLayerTextStyle(clipItem.clipId, layers, effect.styleId)
            } else if (effect.fromClip !== undefined) {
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
        readonly property real grab: Math.max(6, Math.min(9, clipItem.width / 3))
        readonly property real inner: Math.min(grab, clipItem.width / 3)
        readonly property real gap: head ? clipItem.gapBefore : clipItem.gapAfter
        readonly property real reach: gap < 0 ? 8 : Math.min(8, gap * panel.ppf / 2)
        readonly property real overhang: Math.max(grab - inner, reach)
        width: inner + overhang; height: parent.height; enabled: Ui.tool === "select" || Ui.tool === "ripple" || Ui.tool === "roll" || Ui.tool === "rateStretch"
        hoverEnabled: true; preventStealing: true
        readonly property bool rippleHeld: typeof keyWatch !== "undefined" && (keyWatch.modifiers & Qt.ControlModifier) !== 0
        readonly property string cursorKind: Ui.tool === "ripple" || Ui.tool === "roll" || Ui.tool === "slip" || Ui.tool === "slide" ? Ui.tool
                                           : Ui.tool === "rateStretch" ? "stretch" : Ui.tool === "select" ? (rippleHeld ? "ripple" : "trim") : "none"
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
        Loader {
            id: cutMenuLoader; active: false
            sourceComponent: PMenu {
                PMenuItem { objectName: "cutApplyDefaultTransitions"; text: qsTr("Apply Default Transitions"); onTriggered: clipItem.applyCutTransitions(edge.head) }
            }
        }
        onPressed: (event) => {
            Ui.activePanel = "timeline"
            if (event.button === Qt.RightButton) {
                if (!clipItem.selected) timeline.select(clipItem.clipId, false)
                cutMenuLoader.active = true
                cutMenuLoader.item.popup()
                return
            }
            if (!clipItem.selected && !(event.modifiers & Qt.ShiftModifier)) timeline.select(clipItem.clipId, false)
            moved = false
            panel.dragCancelled = false
            pressX = mapToItem(clipItem.parent, event.x, 0).x
            panel.trimId = clipItem.clipId
            panel.trimHead = head
            panel.trimLink = (event.modifiers & Qt.AltModifier) ? 0 : clipItem.link
            snapExclude = panel.trimLink !== 0 && timeline.linkedSelection ? timeline.dragGroup(clipItem.clipId) : [clipItem.clipId]
            panel.dragMode = Ui.tool === "select" ? edge.selectMode(event) : Ui.tool === "rateStretch" ? "stretch" : Ui.tool
            panel.dragFrames = 0
            rollReach = panel.dragMode === "roll" ? timeline.rollLimits(clipItem.clipId, head) : ({})
        }
        property var rollReach: ({})
        function selectMode(event) {
            if (event.modifiers & Qt.ControlModifier) return "ripple"
            if (typeof prefs === "undefined" || !prefs.trimNoModifier) return "trim"
            const joined = head ? clipItem.hasPrev : clipItem.hasNext
            const outer = head ? event.x < 3 : event.x > width - 3
            return joined && outer ? "roll" : "ripple"
        }
        property var snapExclude: []
        function redrag() {
            const q = mapFromItem(null, panel.dragScenePoint.x, panel.dragScenePoint.y)
            move({ x: q.x, y: q.y, modifiers: 0 })
        }
        onPositionChanged: (event) => { move(event) }
        function move(event) {
            if (!pressed || panel.dragCancelled || (pressedButtons & Qt.RightButton)) return
            const x = mapToItem(clipItem.parent, event.x, 0).x
            if (moved) panel.noteDragPointer(edge, event.x, event.y, edge.redrag)
            if (!moved && Math.abs(x - pressX) < 3) return
            if (!moved && panel.dragMode === "ripple" && clipItem.hasPrefs && prefs.timelineLiveRipple)
                panel.rippleFollowers = timeline.rippleFollowers(clipItem.clipId, head)
            moved = true
            let d = Math.round((x - pressX) / panel.ppf)
            const point = head ? clipItem.start : clipItem.start + clipItem.length
            if (Ui.snapping) d = panel.snap(point + d, snapExclude) - point
            if (panel.dragMode === "stretch")
                d = head ? Math.min(clipItem.length - 1, d) : Math.max(1 - clipItem.length, d)
            else if (panel.dragMode === "roll" && rollReach.min !== undefined)
                d = Math.max(rollReach.min, Math.min(rollReach.max, d))
            else
                d = head ? Math.max(-clipItem.inPoint, Math.min(clipItem.length - 1, d))
                         : Math.max(1 - clipItem.length, clipItem.isVideo && clipItem.holdAt >= 0 ? d
                                    : Math.min(clipItem.sourceFrames - clipItem.inPoint - clipItem.length, d))
            if (panel.dragMode === "trim" || panel.dragMode === "ripple") {
                const past = head ? x - (clipItem.start + clipItem.length) * panel.ppf : clipItem.start * panel.ppf - x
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
            panel.showHint(label + panel.signedTimecode(d) + "  " + qsTr("Duration: %1").arg(timeline.timecode(clipItem.length + (head ? -d : d))),
                           clipItem, edge.x + event.x, event.y)
        }
        onReleased: (event) => {
            if (event.button === Qt.RightButton) return
            if (panel.dragCancelled) {
                panel.dragCancelled = false
                return
            }
            const d = panel.dragFrames, mode = panel.dragMode
            const alone = panel.trimLink === 0 && clipItem.link !== 0
            panel.resetDrag()
            panel.endTrimPreview()
            if (!moved) {
                edge.pickEdit(event)
                return
            }
            if (d === 0) return
            if (Ui.editMode(clipItem.clipId, head) !== "" && Ui.selectedEdits.length > 1) {
                Ui.trimSelectedEdits(d)
                return
            }
            if (mode === "roll")
                timeline.rollEdit(clipItem.clipId, head, d)
            else if (mode === "stretch")
                timeline.rateStretch(clipItem.clipId, head, d)
            else
                timeline.trimClip(clipItem.clipId, head, d, mode === "ripple", alone)
        }
        onCanceled: { panel.resetDrag(); panel.endTrimPreview() }
        function pickEdit(event) {
            if (Ui.tool === "rateStretch") return
            const mode = Ui.tool === "ripple" ? "ripple" : Ui.tool === "roll" ? "roll"
                       : (event.modifiers & Qt.ControlModifier) ? "ripple" : "trim"
            const frame = head ? clipItem.start : clipItem.start + clipItem.length
            let ids = [clipItem.clipId]
            if (timeline.linkedSelection && !(event.modifiers & Qt.AltModifier) && clipItem.link !== 0)
                for (const id of timeline.dragGroup(clipItem.clipId)) {
                    const c = timeline.clip(id)
                    if (id !== clipItem.clipId && c.link === clipItem.link && (head ? c.start : c.start + c.length) === frame) ids.push(id)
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
        readonly property color barColor: cursorKind === "ripple" ? "#f2c230" : cursorKind === "stretch" ? Style.accent : "#e5372c"
        Rectangle {
            objectName: "trimEdgeBar"; visible: edge.hot; x: edge.head ? edge.overhang : edge.width - edge.overhang - width
            width: Math.max(1, Math.min(3, clipItem.width / 2)); height: parent.height; color: edge.barColor
        }
        Rectangle {
            visible: edge.hot && edge.cursorKind === "roll" && (edge.head ? clipItem.hasPrev : clipItem.hasNext)
            x: edge.head ? edge.overhang - width : edge.width - edge.overhang; width: 3; height: parent.height; color: edge.barColor
        }
    }
    Loader {
        readonly property real outside: 10
        anchors { fill: parent; leftMargin: -outside; rightMargin: -outside }
        active: clipItem.contentActive; z: 6
        sourceComponent: Component {
            Item {
                Edge { id: headEdge; head: true; anchors.left: parent.left; anchors.leftMargin: 10 - headEdge.overhang }
                Edge { id: tailEdge; head: false; anchors.right: parent.right; anchors.rightMargin: 10 - tailEdge.overhang }
            }
        }
    }
    component Bracket: Item {
        required property bool head
        readonly property string mode: Ui.editMode(clipItem.clipId, head)
        objectName: "editBracket"; visible: mode !== ""; x: !visible || head ? 0 : clipItem.width - width
        width: visible ? Math.max(3, Math.min(8, clipItem.width / 2)) : 0; height: visible ? clipItem.height : 0; z: 32
        readonly property color tint: mode === "ripple" ? "#f2c230" : "#e5372c"
        Rectangle { x: parent.head ? 0 : parent.width - 3; width: 3; height: parent.height; color: parent.tint }
        Rectangle { width: parent.width; height: 3; color: parent.tint }
        Rectangle { y: parent.height - 3; width: parent.width; height: 3; color: parent.tint }
    }
    HoverHandler { id: clipHover }
    readonly property bool fadeHandlesOn: (isVideo ? panel.clipPrefs.videoFades : panel.clipPrefs.audioFades)
                                         && kind !== "leader" && height >= 16 && !moving && !trimming && trackInfo.locked !== true
    component FadeHandle: Item {
        id: fade
        required property bool head
        readonly property real frames: head ? clipItem.transIn : clipItem.transOut
        readonly property string defaultType: clipItem.isVideo ? panel.clipPrefs.transitionVideoDefault : panel.clipPrefs.transitionAudioDefault
        property bool dragging: false
        objectName: head ? "fadeIn" : "fadeOut"; visible: clipItem.fadeHandlesOn && clipItem.width >= 40
        readonly property bool shown: clipHover.hovered || area.containsMouse || dragging
        z: 31; width: 14; height: 14
        readonly property real edgeRoom: Math.max(3, Math.min(9, clipItem.width / 3))
        readonly property real cover: head ? clipItem.headCover : clipItem.tailCover
        x: Math.max(edgeRoom, Math.min(clipItem.width - width - edgeRoom,
                                       frames <= 0 ? (head ? edgeRoom : clipItem.width - width - edgeRoom)
                                                   : head ? cover - width + 1 : clipItem.width - cover - 1))
        y: clipItem.transUnderName ? clipItem.transTop - 5 : 0
        Rectangle {
            x: fade.head ? 2 : parent.width - width - 2; y: 2; width: 8; height: 8; radius: 1; opacity: fade.shown ? 1 : 0
            color: area.containsMouse || fade.dragging ? "white" : Qt.rgba(1, 1, 1, 0.8); border.color: Qt.rgba(0, 0, 0, 0.6)
        }
        MouseArea {
            id: area; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.SizeHorCursor
            Component.onCompleted: if (typeof trimCursors !== "undefined") trimCursors.apply(area, "fade", false)
            preventStealing: true
            property real pressX
            property real startFrames
            property string type
            onPressed: (event) => {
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
                if (!pressed) return
                const at = mapToItem(clipItem, event.x, 0).x
                const dx = fade.head ? at - pressX : pressX - at
                const frames = Math.max(0, Math.min(clipItem.length, Math.round(startFrames + dx / panel.ppf)))
                const now = fade.head ? clipItem.transIn : clipItem.transOut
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
    function transitionHint(from, frames) {
        if (frames <= 0) return qsTr("Transition will be cleared.")
        const delta = Math.round(frames - from)
        return (delta < 0 ? "-" : "+") + timeline.timecode(Math.abs(delta)) + "   " + qsTr("Duration: %1").arg(timeline.timecode(frames))
    }
    Loader {
        anchors.fill: parent; z: 31; active: clipItem.contentActive
        sourceComponent: Component {
            Item {
                Bracket { head: true }
                Bracket { head: false }
                FadeHandle { head: true }
                FadeHandle { head: false }
            }
        }
    }
    component TransitionBox: Rectangle {
        id: box
        required property bool head
        readonly property real frames: head ? clipItem.transIn : clipItem.transOut
        readonly property bool paired: head ? clipItem.hasPrev : clipItem.hasNext
        readonly property string type: head ? clipItem.transInType : clipItem.transOutType
        readonly property bool picked: Ui.selectedTransition !== null && Ui.selectedTransition.clipId === clipItem.clipId
                                       && Ui.selectedTransition.head === head
        readonly property real lead: paired ? (head ? clipItem.transInLead : clipItem.transOutLead) : 0
        readonly property var shortfall: paired ? (head ? clipItem.shortfallIn : clipItem.shortfallOut) : ({ start: 0, end: 0 })
        readonly property real cut: head ? clipItem.start : clipItem.start + clipItem.length
        readonly property bool lit: picked || (paired && Ui.selectedTransition !== null && Ui.selectedTransition.track === clipItem.track
                                              && Ui.selectedTransition.cut === cut && Ui.selectedTransition.head !== head)
        function pick() { Ui.selectedTransition = { clipId: clipItem.clipId, head: box.head, track: clipItem.track, cut: box.cut } }
        visible: frames > 0; z: 30; y: clipItem.transTop; height: clipItem.transHeight
        width: Math.max(2, Math.min(clipItem.width, (paired ? (head ? frames - lead : lead) : frames) * panel.ppf)); x: 0; color: "transparent"; clip: true
        readonly property int ease: head ? clipItem.transInEase : clipItem.transOutEase
        readonly property var curve: timeline.transitionCurve(type, ease < 0 ? 0 : Math.floor(ease / 1000), ease < 0 ? 0 : ease % 1000, 24)
        Item {
            id: whole; x: box.head && box.paired ? -box.lead * panel.ppf : 0; width: Math.max(4, box.frames * panel.ppf); height: box.height
            Rectangle {
                anchors.fill: parent; radius: 1; color: box.lit ? Qt.rgba(0.80, 0.80, 0.84, 0.50) : Qt.rgba(0.03, 0.03, 0.07, 0.66)
                border.color: box.lit ? "white" : Qt.rgba(1, 1, 1, 0.62); border.width: box.lit ? 2 : 1
            }
            Canvas {
                id: ramp; x: 1; y: 1
                readonly property real span: Math.max(1, whole.width - 2)
                width: span <= 48 ? 48 : span <= 96 ? 96 : span <= 192 ? 192 : span <= 384 ? 384 : 768; height: Math.max(1, whole.height - 2)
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
                    if (n < 1) return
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
            Rectangle {
                x: 2; y: 2; visible: whole.width > 30 && whole.height >= 12; width: Math.min(label.implicitWidth + 8, whole.width - 5)
                height: Math.min(14, whole.height - 4); radius: 2; color: box.lit ? Qt.rgba(0.03, 0.03, 0.07, 0.62) : Qt.rgba(0.03, 0.03, 0.07, 0.4)
                Text {
                    id: label; objectName: "transitionName"; x: 4; width: parent.width - 6; anchors.verticalCenter: parent.verticalCenter
                    text: Ui.transitionName(box.type); color: "white"; font.family: Style.font; font.pixelSize: 10; elide: Text.ElideRight
                }
            }
            Repeater {
                model: box.shortfall.start > 0 || box.shortfall.end > 0 ? [true, false] : []
                Loader {
                    id: warning
                    required property bool modelData
                    readonly property real span: (modelData ? box.shortfall.start : box.shortfall.end) * panel.ppf
                    active: span > 0; objectName: modelData ? "insufficientStart" : "insufficientEnd"; x: modelData ? 0 : whole.width - width
                    width: Math.min(whole.width, span); height: whole.height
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
            readonly property real edgeStrip: Math.min(9, box.width / 3)
            anchors { fill: parent; leftMargin: box.head ? edgeStrip : 0; rightMargin: box.head ? 0 : edgeStrip }
            acceptedButtons: Qt.LeftButton | Qt.RightButton; cursorShape: Qt.PointingHandCursor; preventStealing: true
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
                if (!pressed || !box.paired || !(pressedButtons & Qt.LeftButton) || trackInfo.locked === true) return
                const dx = mapToGlobal(event.x, 0).x - pressGlobalX
                if (!rolling && Math.abs(dx) < 6) return
                rolling = true
                const want = Math.round(dx / panel.ppf)
                if (want !== rolled && timeline.rollTransitionCut(clipItem.clipId, box.head, want - rolled)) rolled = want
                panel.showHint(qsTr("Move Cut %1").arg(timeline.timecode(Math.abs(rolled))), clipItem, mapToItem(clipItem, event.x, 0).x, 0)
            }
            onReleased: { rolling = false; panel.hint = "" }
            onDoubleClicked: {
                box.pick()
                if (Ui.transitionDialog)
                    Ui.transitionDialog.openFor(clipItem.clipId, box.head)
            }
        }
        MouseArea {
            id: lengthEdge; width: 6; height: parent.height; x: box.head ? parent.width - 3 : -3; cursorShape: Qt.SizeHorCursor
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
                if (!pressed) return
                const dx = mapToItem(clipItem, event.x, 0).x - pressX
                const scale = box.paired && Math.abs(box.lead * 2 - box.frames) <= 1 ? 2 : 1
                const wanted = Math.round(startFrames + (box.head ? dx : -dx) * scale / panel.ppf)
                clears = wanted <= 0
                const frames = Math.max(1, wanted)
                if (frames !== box.frames) timeline.setClipTransition(clipItem.clipId, box.head, frames, box.type)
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
        Loader { id: transitionMenuLoader; active: false; sourceComponent: transitionMenuComponent }
        Component { id: transitionMenuComponent
        PMenu {
            id: transitionMenu
            readonly property bool isDefault: box.type === (clipItem.isVideo ? panel.clipPrefs.transitionVideoDefault : panel.clipPrefs.transitionAudioDefault)
            PMenuItem {
                text: qsTr("Set Selected as Default Transition"); enabled: !transitionMenu.isDefault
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
                text: qsTr("Paste"); enabled: !!Ui.transitionClipboard && Ui.transitionClipboard.video === clipItem.isVideo
                onTriggered: timeline.setClipTransition(clipItem.clipId, box.head, Ui.transitionClipboard.frames, Ui.transitionClipboard.type)
            }
            PMenu {
                title: qsTr("Replace With")
                Repeater {
                    model: clipItem.isVideo ? Ui.videoTransitions : Ui.audioTransitions
                    PMenuItem {
                        required property string modelData
                        text: Ui.transitionName(modelData); checkable: true; checked: box.type === modelData
                        onTriggered: timeline.setClipTransition(clipItem.clipId, box.head, box.frames, modelData)
                    }
                }
            }
            PMenuSeparator {}
            PMenuItem { text: qsTr("Clear"); onTriggered: { timeline.setClipTransition(clipItem.clipId, box.head, 0, ""); Ui.selectedTransition = null } }
        }
        }
    }
    Loader { active: clipItem.transIn > 0 && clipItem.contentActive; z: 30; sourceComponent: Component { TransitionBox { head: true } } }
    Loader { active: clipItem.transOut > 0 && clipItem.contentActive; z: 30; x: clipItem.width - width; sourceComponent: Component { TransitionBox { head: false } } }
    Loader {
        active: clipItem.isVideo && typeof screenTools !== "undefined" && (screenTools.revision, screenTools.hasZoom(clipItem.clipId)); z: 25
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; bottomMargin: 1 }
        sourceComponent: Component { ZoomLane { host: clipItem; panel: clipItem.panel } }
    }
}
