import QtQuick
import QtQuick.Layouts
import A1Edit

// The timeline panel's Voice tab: an audio-only multitrack session for
// recording a voice line by line and cutting it, apart from the sequence
// (voiceSession, voiceTimeline, voicePlayer, voiceRecorder in main.cpp).
//
// Line by line: Record starts a take at the playhead on the armed track
// (else the lane last clicked) and plays on. While it records, Next Line
// ends the line and goes straight into the next one (each line its own
// clip, end to end, the microphone never closing); Redo Line throws the
// current line away and records it again from its start; Stop ends it.
// While recording, Return, Backspace and Escape do the same three.
Rectangle {
    id: editor
    color: Style.panelAlt
    clip: true

    readonly property real fps: voiceTimeline.fps > 0 ? voiceTimeline.fps : 60
    property real ppf: 3            // pixels a frame (180 a second)
    property real scroll: 0          // frames at the lanes' left edge
    property real vscroll: 0         // pixels scrolled down the lanes
    readonly property int laneHeight: 92
    readonly property int headerWidth: 168
    readonly property int rulerHeight: 24
    readonly property real lanesWidth: Math.max(1, width - headerWidth)
    readonly property var tracks: voiceTimeline.tracks.filter(t => !t.video)
    // Track index -> lane row.
    readonly property var rowOf: { const m = {}; tracks.forEach((t, i) => m[t.index] = i); return m }
    // The lane recorded onto when no track is armed: the last one clicked.
    property int targetTrack: tracks.length > 0 ? tracks[0].index : 0
    // The armed track (its R lit), or -1.
    property int armed: -1
    readonly property int recordTrack: armed >= 0 ? armed : targetTrack
    // Lines recorded since Record, for the toolbar.
    property int lines: 0
    property bool startWhenAllowed: false

    // What's on screen, widened to whole pages so clips' visibility only
    // re-evaluates when the view crosses a page, not every scroll pixel.
    readonly property real pageFrames: Math.max(60, lanesWidth / ppf)
    readonly property real viewFrom: (Math.floor(scroll / pageFrames) - 1) * pageFrames
    readonly property real viewTo: (Math.floor(scroll / pageFrames) + 3) * pageFrames

    Component.onCompleted: Ui.voiceEditor = editor
    Component.onDestruction: if (Ui.voiceEditor === editor) Ui.voiceEditor = null

    function timeText(frame) {
        const s = Math.max(0, frame) / fps
        const m = Math.floor(s / 60)
        const sec = s - m * 60
        return m + ":" + (sec < 10 ? "0" : "") + sec.toFixed(2)
    }
    function frameAtX(x) { return Math.max(0, Math.round(scroll + x / ppf)) }
    function zoom(factor, anchorX) {
        const at = scroll + anchorX / ppf
        ppf = Math.max(0.05, Math.min(40, ppf * factor))
        scroll = Math.max(0, at - anchorX / ppf)
    }
    function seek(frame) { voicePlayer.seek(Math.max(0, Math.round(frame))) }

    // ---- recording, line by line ----
    function recordLine() {
        if (voiceRecorder.recording) {
            if (voiceRecorder.nextTake(Math.round(voicePlayer.position)))
                lines += 1
            return true
        }
        const access = voiceRecorder.microphoneAccess()
        if (access !== 0) {
            startWhenAllowed = access === 1
            voiceRecorder.requestMicrophone() // refused: it says where to allow it
            return false
        }
        const at = Math.round(voicePlayer.position)
        if (!voiceRecorder.start(recordTrack, at, project.recordingsFolder()))
            return false
        lines = 1
        voicePlayer.runOn = true
        if (!voicePlayer.playing)
            voicePlayer.play()
        return true
    }
    function redoLine() {
        if (!voiceRecorder.recording)
            return false
        const at = voiceRecorder.fileFrame
        voicePlayer.seek(at)
        return voiceRecorder.redoTake(at)
    }
    function stopAll() {
        if (voiceRecorder.recording)
            voiceRecorder.stop()
        voicePlayer.pause()
        voicePlayer.runOn = false
    }
    Connections {
        target: voiceRecorder
        function onMicrophoneAnswered(allowed) {
            const go = editor.startWhenAllowed
            editor.startWhenAllowed = false
            if (allowed && go)
                editor.recordLine()
        }
        function onMessage(text) { Ui.toast(text) }
    }
    Connections {
        target: voiceSession
        function onMessage(text) { Ui.toast(text) }
    }
    // The input is open (metering) only while a track is armed here.
    Binding { target: voiceRecorder; property: "armedTrack"; value: editor.visible ? editor.armed : -1 }

    // ---- clip edits ----
    // A copy: the property reads back live, so clearing the selection
    // would empty a list kept from it.
    function selection() { return Array.from(voiceTimeline.selection) }
    function splitAtPlayhead() {
        const at = Math.round(voicePlayer.position)
        const ids = selection()
        voiceTimeline.beginGesture()
        if (ids.length > 0)
            ids.forEach(id => voiceTimeline.splitClip(id, at))
        else
            voiceTimeline.splitAt(at, true)
        voiceTimeline.endGesture()
    }
    function mergeSelected() {
        const ids = selection()
        if (ids.length < 2) {
            Ui.toast(qsTr("Select two or more clips to merge"))
            return
        }
        voiceSession.mergeClips(ids, project.recordingsFolder())
    }
    function sendSelected() {
        let ids = selection()
        if (ids.length === 0) {
            voiceTimeline.selectAll()
            ids = selection()
            voiceTimeline.clearSelection()
        }
        if (ids.length === 0)
            return
        const track = timeline.audioTarget >= 0 ? timeline.audioTarget : (timeline.tracks.find(t => !t.video) || { index: -1 }).index
        if (voiceSession.sendToSequence(ids, project.recordingsFolder(), track, Math.round(program.position)))
            Ui.toast(qsTr("Sending to the sequence at the playhead"))
    }
    // The app's commands while this tab is active: edits act on the
    // session, not the sequence. True when handled here.
    function runCommand(id) {
        switch (id) {
        case "edit.undo": voiceTimeline.undo(); return true
        case "edit.redo": voiceTimeline.redo(); return true
        case "edit.clear": voiceTimeline.deleteSelection(false); return true
        case "edit.rippleDelete": voiceTimeline.deleteSelection(true); return true
        case "edit.selectAll": voiceTimeline.selectAll(); return true
        case "edit.deselectAll": voiceTimeline.clearSelection(); return true
        case "sequence.addEdit": splitAtPlayhead(); return true
        case "voiceOver.recordLine": recordLine(); return true
        case "voiceOver.redoLine": redoLine(); return true
        case "voiceOver.stop": stopAll(); return true
        case "play.toggle":
            if (!voiceRecorder.recording)
                return false
            stopAll()
            return true
        }
        return false
    }
    // Keys that mean the line while recording, whatever they're bound to.
    function runRecordingKey(sequence) {
        if (!voiceRecorder.recording)
            return false
        if (sequence === "Return" || sequence === "Enter") { recordLine(); return true }
        if (sequence === "Backspace") { redoLine(); return true }
        if (sequence === "Escape") { stopAll(); return true }
        return false
    }

    // The playhead stays on screen while playing.
    Connections {
        target: voicePlayer
        function onPositionChanged() {
            if (!voicePlayer.playing)
                return
            const x = (voicePlayer.position - editor.scroll) * editor.ppf
            if (x > editor.lanesWidth - 24 || x < 0)
                editor.scroll = Math.max(0, voicePlayer.position - 24 / editor.ppf)
        }
    }

    component Chip: Rectangle {
        id: chip
        property string text
        property bool on: false
        property color onColor: Style.accent
        signal clicked()
        width: 22; height: 18; radius: 3
        color: on ? onColor : (chipMouse.containsMouse ? Style.hover : Style.raised)
        Text { anchors.centerIn: parent; text: chip.text; color: chip.on ? "white" : Style.text; font.pixelSize: 11; font.bold: true }
        MouseArea { id: chipMouse; anchors.fill: parent; hoverEnabled: true; onClicked: chip.clicked() }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // ---- toolbar ----
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 34
            color: Style.header
            RowLayout {
                anchors { fill: parent; leftMargin: 8; rightMargin: 8 }
                spacing: 4
                IconButton { icon: "toStart"; tip: qsTr("Go to Start"); onClicked: { editor.seek(0); editor.scroll = 0 } }
                IconButton { icon: voicePlayer.playing ? "pause" : "play"; tip: qsTr("Play / Pause"); shortcut: "Space"
                             onClicked: voiceRecorder.recording ? editor.stopAll() : voicePlayer.togglePlay() }
                IconButton { icon: "stop"; tip: qsTr("Stop Recording"); shortcut: Ui.keyText("voiceOver.stop")
                             onClicked: editor.stopAll() }
                IconButton {
                    objectName: "voiceRecordButton"
                    icon: "record"
                    tint: voiceRecorder.recording ? Style.danger : Style.text
                    checked: voiceRecorder.recording
                    tip: voiceRecorder.recording ? qsTr("Next Line") : qsTr("Record")
                    shortcut: Ui.keyText("voiceOver.recordLine")
                    onClicked: editor.recordLine()
                }
                IconButton { icon: "chevronsRight"; tip: qsTr("Next Line (Return while recording)"); enabled: voiceRecorder.recording; onClicked: editor.recordLine() }
                IconButton { icon: "undo"; tip: qsTr("Redo Line (Backspace while recording)"); enabled: voiceRecorder.recording; onClicked: editor.redoLine() }
                Text {
                    Layout.leftMargin: 8
                    text: editor.timeText(voicePlayer.position)
                    color: Style.text
                    font.family: "Menlo"
                    font.pixelSize: 13
                }
                Text {
                    Layout.leftMargin: 8
                    visible: voiceRecorder.recording
                    text: qsTr("● Line %1").arg(editor.lines)
                    color: Style.danger
                    font.pixelSize: 12
                    font.bold: true
                }
                Item { Layout.fillWidth: true }
                IconButton { icon: "razor"; tip: qsTr("Split at Playhead"); shortcut: "Ctrl+K"; onClicked: editor.splitAtPlayhead() }
                IconButton { icon: "link"; tip: qsTr("Merge Clips"); enabled: voiceTimeline.selection.length > 1 && !voiceSession.busy; onClicked: editor.mergeSelected() }
                IconButton { icon: "exportArrow"; tip: qsTr("Send to Sequence (selected clips, or all)"); enabled: !voiceSession.busy; onClicked: editor.sendSelected() }
                IconButton { icon: "trash"; tip: qsTr("Delete"); enabled: voiceTimeline.selection.length > 0; onClicked: voiceTimeline.deleteSelection(false) }
                IconButton { icon: "plus"; tip: qsTr("Add Track"); onClicked: voiceTimeline.addTrack(false) }
                IconButton { icon: "zoom"; tip: qsTr("Zoom In (Ctrl+wheel)"); onClicked: editor.zoom(1.5, (voicePlayer.position - editor.scroll) * editor.ppf) }
            }
        }

        // ---- ruler, track headers and lanes ----
        Item {
            id: body
            Layout.fillWidth: true
            Layout.fillHeight: true

            // Wheel: up and down the tracks; Shift (or a sideways swipe)
            // along time; Ctrl/Cmd zooms around the pointer.
            WheelHandler {
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                onWheel: (event) => {
                    const dx = event.angleDelta.x, dy = event.angleDelta.y
                    if (event.modifiers & (Qt.ControlModifier | Qt.MetaModifier)) {
                        editor.zoom(dy > 0 ? 1.15 : 1 / 1.15, Math.max(0, event.x - editor.headerWidth))
                    } else if ((event.modifiers & Qt.ShiftModifier) || Math.abs(dx) > Math.abs(dy)) {
                        const d = Math.abs(dx) > Math.abs(dy) ? dx : dy
                        editor.scroll = Math.max(0, editor.scroll - d / 2 / editor.ppf)
                    } else {
                        const max = Math.max(0, editor.tracks.length * editor.laneHeight - (body.height - editor.rulerHeight))
                        editor.vscroll = Math.max(0, Math.min(max, editor.vscroll - dy / 2))
                    }
                }
            }

            // Ruler
            Rectangle {
                id: ruler
                x: editor.headerWidth
                width: parent.width - editor.headerWidth
                height: editor.rulerHeight
                color: Style.header
                clip: true
                // A label every 70 px or more, on a round step.
                readonly property real step: {
                    const steps = [0.05, 0.1, 0.25, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600]
                    for (const s of steps)
                        if (s * editor.fps * editor.ppf >= 70)
                            return s
                    return 1200
                }
                readonly property real stepPx: step * editor.fps * editor.ppf
                readonly property real firstTick: Math.floor(editor.scroll / editor.fps / step) * step
                Repeater {
                    model: Math.ceil(ruler.width / ruler.stepPx) + 2
                    Item {
                        required property int index
                        readonly property real sec: ruler.firstTick + index * ruler.step
                        x: (sec * editor.fps - editor.scroll) * editor.ppf
                        height: ruler.height
                        Rectangle { width: 1; height: 8; anchors.bottom: parent.bottom; color: Style.textFaint }
                        Text {
                            x: 3; y: 3
                            text: editor.timeText(parent.sec * editor.fps).replace(/\.00$/, "")
                            color: Style.textDim
                            font.pixelSize: 10
                        }
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    onPressed: (mouse) => editor.seek(editor.frameAtX(mouse.x))
                    onPositionChanged: (mouse) => { if (pressed) editor.seek(editor.frameAtX(mouse.x)) }
                }
            }

            // Lanes: headers on the left, clips on the right.
            Item {
                id: laneArea
                y: editor.rulerHeight
                width: parent.width
                height: parent.height - editor.rulerHeight
                clip: true

                Item {
                    id: laneContent
                    y: -editor.vscroll
                    width: parent.width
                    height: editor.tracks.length * editor.laneHeight

                    Repeater {
                        model: editor.tracks
                        Item {
                            id: laneRow
                            required property var modelData
                            required property int index
                            readonly property int trackIndex: modelData.index
                            y: index * editor.laneHeight
                            width: laneContent.width
                            height: editor.laneHeight

                            // Header
                            Rectangle {
                                width: editor.headerWidth
                                height: parent.height - 1
                                color: editor.targetTrack === laneRow.trackIndex ? Style.raised : Style.panel
                                Rectangle { width: 3; height: parent.height; color: editor.armed === laneRow.trackIndex ? Style.danger : "#3fae6a" }
                                MouseArea { anchors.fill: parent; onPressed: editor.targetTrack = laneRow.trackIndex }
                                Text {
                                    x: 10; y: 8
                                    width: parent.width - 20
                                    text: laneRow.modelData.name
                                    color: Style.text
                                    font.pixelSize: 12
                                    elide: Text.ElideRight
                                }
                                Row {
                                    x: 10; y: 30
                                    spacing: 4
                                    Chip { text: "M"; on: laneRow.modelData.muted; onColor: "#c9a227"
                                           onClicked: voiceTimeline.setTrackFlag(laneRow.trackIndex, "muted", !laneRow.modelData.muted) }
                                    Chip { text: "S"; on: laneRow.modelData.solo; onColor: "#2d8ceb"
                                           onClicked: voiceTimeline.setTrackFlag(laneRow.trackIndex, "solo", !laneRow.modelData.solo) }
                                    Chip { objectName: "voiceArm"; text: "R"; on: editor.armed === laneRow.trackIndex; onColor: Style.danger
                                           onClicked: editor.armed = editor.armed === laneRow.trackIndex ? -1 : laneRow.trackIndex }
                                }
                                // The armed track's input level.
                                Rectangle {
                                    visible: editor.armed === laneRow.trackIndex
                                    x: 10; y: 56
                                    width: parent.width - 20; height: 6; radius: 2
                                    color: Style.field
                                    Rectangle {
                                        height: parent.height; radius: 2
                                        width: parent.width * Math.min(1, voiceRecorder.level)
                                        color: voiceRecorder.level > 0.9 ? Style.danger : "#3fae6a"
                                    }
                                }
                            }
                            // Lane background
                            Rectangle {
                                x: editor.headerWidth
                                width: parent.width - editor.headerWidth
                                height: parent.height - 1
                                color: editor.targetTrack === laneRow.trackIndex ? Qt.lighter(Style.panelAlt, 1.15) : Style.panelAlt
                                MouseArea {
                                    anchors.fill: parent
                                    onPressed: (mouse) => {
                                        editor.targetTrack = laneRow.trackIndex
                                        voiceTimeline.clearSelection()
                                        editor.seek(editor.frameAtX(mouse.x))
                                    }
                                }
                            }
                            Rectangle { y: parent.height - 1; width: parent.width; height: 1; color: Style.border }
                        }
                    }

                    // Clips, in one layer over the lanes, moved as one by the scroll.
                    Item {
                        id: clipLayer
                        x: editor.headerWidth
                        width: parent.width - editor.headerWidth
                        height: parent.height
                        clip: true
                        Item {
                            id: timeLayer
                            x: -editor.scroll * editor.ppf
                            height: parent.height
                            // A move in progress: the selected clips follow it.
                            property real dragFrames: 0
                            property int dragRows: 0

                            Repeater {
                                id: clipRepeater
                                model: voiceTimeline
                                Rectangle {
                                    id: clipItem
                                    required property int clipId
                                    required property int track
                                    required property real start
                                    required property real length
                                    required property real inUs
                                    required property string name
                                    required property string path
                                    required property bool selected
                                    required property bool isVideo
                                    readonly property int row: editor.rowOf[track] !== undefined ? editor.rowOf[track] : -1
                                    readonly property bool onScreen: start + length >= editor.viewFrom && start <= editor.viewTo
                                    readonly property real moving: selected ? timeLayer.dragFrames : 0
                                    property real trimHead: 0
                                    property real trimTail: 0
                                    visible: row >= 0 && !isVideo && onScreen
                                    x: (start + moving + trimHead) * editor.ppf
                                    y: (row + (selected ? timeLayer.dragRows : 0)) * editor.laneHeight + 2
                                    width: Math.max(2, (length - trimHead + trimTail) * editor.ppf)
                                    height: editor.laneHeight - 5
                                    radius: 3
                                    color: selected ? "#c0392b" : "#a5302a"
                                    border.width: selected ? 2 : 1
                                    border.color: selected ? "#ffd2cc" : "#5a1612"

                                    // Only what's on screen of the clip is drawn.
                                    readonly property real visLeft: Math.max(0, -(x + timeLayer.x))
                                    readonly property real visRight: Math.min(width, clipLayer.width - (x + timeLayer.x))
                                    readonly property real usPerPixel: 1e6 / editor.fps / editor.ppf
                                    Waveform {
                                        visible: clipItem.visible && clipItem.visRight > clipItem.visLeft
                                        x: clipItem.visLeft
                                        y: 16
                                        width: Math.max(0, clipItem.visRight - clipItem.visLeft)
                                        height: parent.height - 18
                                        path: visible ? clipItem.path : ""
                                        startUs: clipItem.inUs + (clipItem.trimHead / editor.fps * 1e6) + clipItem.visLeft * clipItem.usPerPixel
                                        endUs: clipItem.inUs + (clipItem.trimHead / editor.fps * 1e6) + clipItem.visRight * clipItem.usPerPixel
                                        color: "#f4dcd8"
                                        rectified: false
                                        showClipping: true
                                        clipColor: "#ffe14d"
                                    }
                                    Text {
                                        x: Math.max(4, clipItem.visLeft + 4); y: 1
                                        width: Math.max(0, clipItem.visRight - x - 4)
                                        text: clipItem.name
                                        color: "#ffe9e6"
                                        font.pixelSize: 11
                                        elide: Text.ElideRight
                                    }
                                    // Body: select, move (also to another lane), right-click menu.
                                    MouseArea {
                                        id: bodyMouse
                                        anchors.fill: parent
                                        anchors.leftMargin: 6
                                        anchors.rightMargin: 6
                                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                                        property real pressX: 0
                                        property real pressY: 0
                                        property bool dragging: false
                                        onPressed: (mouse) => {
                                            const additive = mouse.modifiers & (Qt.ShiftModifier | Qt.ControlModifier | Qt.MetaModifier)
                                            if (!clipItem.selected || additive)
                                                voiceTimeline.select(clipItem.clipId, additive)
                                            editor.targetTrack = clipItem.track
                                            if (mouse.button === Qt.RightButton) {
                                                clipMenu.popup()
                                                return
                                            }
                                            const p = mapToItem(laneContent, mouse.x, mouse.y)
                                            pressX = p.x; pressY = p.y
                                            dragging = false
                                        }
                                        onPositionChanged: (mouse) => {
                                            if (!pressed || pressedButtons !== Qt.LeftButton)
                                                return
                                            const p = mapToItem(laneContent, mouse.x, mouse.y)
                                            if (!dragging && Math.abs(p.x - pressX) < 3 && Math.abs(p.y - pressY) < 3)
                                                return
                                            dragging = true
                                            timeLayer.dragFrames = Math.round((p.x - pressX) / editor.ppf)
                                            timeLayer.dragRows = Math.round((p.y - pressY) / editor.laneHeight)
                                        }
                                        onReleased: {
                                            if (dragging && (timeLayer.dragFrames !== 0 || timeLayer.dragRows !== 0))
                                                voiceTimeline.moveClips(voiceTimeline.selection, timeLayer.dragFrames, timeLayer.dragRows)
                                            dragging = false
                                            timeLayer.dragFrames = 0
                                            timeLayer.dragRows = 0
                                        }
                                        onDoubleClicked: editor.seek(clipItem.start)
                                    }
                                    // Edges: trim.
                                    Repeater {
                                        model: 2
                                        MouseArea {
                                            required property int index
                                            readonly property bool head: index === 0
                                            x: head ? 0 : parent.width - 6
                                            width: 6
                                            height: parent.height
                                            cursorShape: Qt.SizeHorCursor
                                            property real pressX: 0
                                            onPressed: (mouse) => pressX = mapToItem(laneContent, mouse.x, 0).x
                                            onPositionChanged: (mouse) => {
                                                if (!pressed)
                                                    return
                                                const d = Math.round((mapToItem(laneContent, mouse.x, 0).x - pressX) / editor.ppf)
                                                if (head)
                                                    clipItem.trimHead = Math.min(d, clipItem.length - 1)
                                                else
                                                    clipItem.trimTail = Math.max(d, 1 - clipItem.length)
                                            }
                                            onReleased: {
                                                const d = head ? clipItem.trimHead : clipItem.trimTail
                                                clipItem.trimHead = 0
                                                clipItem.trimTail = 0
                                                if (d !== 0)
                                                    voiceTimeline.trimClip(clipItem.clipId, head, d)
                                            }
                                        }
                                    }
                                }
                            }

                            // The take as it records.
                            Rectangle {
                                objectName: "voiceLiveTake"
                                readonly property real span: Math.max(0, voicePlayer.position - voiceRecorder.fileFrame)
                                readonly property int row: editor.rowOf[voiceRecorder.track] !== undefined ? editor.rowOf[voiceRecorder.track] : -1
                                visible: voiceRecorder.recording && row >= 0
                                x: voiceRecorder.fileFrame * editor.ppf
                                y: row * editor.laneHeight + 2
                                width: Math.max(2, span * editor.ppf)
                                height: editor.laneHeight - 5
                                radius: 3
                                color: "#d9463b"
                                border.color: "#ffd2cc"
                                Waveform {
                                    x: 0; y: 16
                                    width: parent.width
                                    height: parent.height - 18
                                    path: parent.visible ? voiceRecorder.livePath : ""
                                    startUs: 0
                                    endUs: parent.span / editor.fps * 1e6
                                    color: "#fff1ee"
                                    rectified: false
                                }
                                Text { x: 4; y: 1; text: qsTr("Recording line %1").arg(editor.lines); color: "white"; font.pixelSize: 11; font.bold: true }
                            }
                        }
                    }
                }

                // Playhead
                Rectangle {
                    readonly property real px: (voicePlayer.position - editor.scroll) * editor.ppf
                    visible: px >= 0 && px <= editor.lanesWidth
                    x: editor.headerWidth + px
                    width: 1
                    height: parent.height
                    color: voiceRecorder.recording ? Style.danger : "#e84b3c"
                }
            }
            Rectangle {
                id: playheadCap
                readonly property real px: (voicePlayer.position - editor.scroll) * editor.ppf
                visible: px >= 0 && px <= editor.lanesWidth
                x: editor.headerWidth + px - 5
                y: editor.rulerHeight - 10
                width: 11; height: 10
                color: "#e84b3c"
            }
            // Empty session hint.
            Text {
                anchors.centerIn: parent
                visible: clipRepeater.count === 0 && !voiceRecorder.recording
                text: qsTr("Press %1 to record. While recording: Return next line · Backspace redo line · Escape stop")
                      .arg(Ui.keyText("voiceOver.recordLine") || "Alt+R")
                color: Style.textFaint
                font.pixelSize: 12
            }
        }
    }

    PMenu {
        id: clipMenu
        PMenuItem { text: qsTr("Split at Playhead"); onTriggered: editor.splitAtPlayhead() }
        PMenuItem { text: qsTr("Merge Clips"); enabled: voiceTimeline.selection.length > 1 && !voiceSession.busy; onTriggered: editor.mergeSelected() }
        PMenuItem { text: qsTr("Send to Sequence"); enabled: !voiceSession.busy; onTriggered: editor.sendSelected() }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Delete"); onTriggered: voiceTimeline.deleteSelection(false) }
        PMenuItem { text: qsTr("Ripple Delete"); onTriggered: voiceTimeline.deleteSelection(true) }
    }
}
