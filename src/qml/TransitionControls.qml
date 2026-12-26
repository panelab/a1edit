import QtQuick
import A1Edit

// Effect Controls for a picked transition, laid out as Premiere's: the
// preview with Duration and Alignment beside the A / fx / B timeline of the
// cut, then the transition as an effect with its Transition Timing, the
// Visual Curve Editor (Ease In and Ease Out), its Type and its own settings.
// Audio transitions get the same panel with their gain curves.
Rectangle {
    id: panel
    // Ui.selectedTransition: {clipId, head}; null hides the panel.
    property var pick: null
    // Effect Controls' own split, so the cut's timeline sits where a clip's
    // keyframe lanes do; laneWidth 0 leaves it out.
    property real leftWidth: width
    property real laneWidth: 0

    visible: pick !== null
    color: Style.panel

    property var clip: ({})
    // Bumped on every edit while shown (the handles and the lead depend on
    // the neighbours too); `revision` once this clip itself changed and the
    // edit has paused, for the previews.
    property int editRevision: 0
    property int revision: 0
    property string signature: ""
    property bool actualSources: false
    property var open: ({ group: true, timing: false, curve: true, graph: true })
    function toggle(key) {
        const next = Object.assign({}, open)
        next[key] = !next[key]
        open = next
    }

    function refresh() {
        if (!pick || !visible)
            return
        clip = timeline.clip(pick.clipId)
        editRevision++
        const now = JSON.stringify(clip)
        if (now !== signature) {
            signature = now
            previewSettle.restart()
        }
        if (!cutLane.dragging)
            cutLane.refit()
    }
    onPickChanged: { clip = pick ? timeline.clip(pick.clipId) : ({}); signature = ""; refresh(); cutLane.refit() }
    onVisibleChanged: if (visible) refresh()
    Connections {
        target: timeline
        enabled: panel.visible
        function onChanged() { panel.refresh() }
    }
    Timer { id: previewSettle; interval: 150; onTriggered: panel.revision++ }
    Connections {
        target: Ui
        enabled: panel.visible
        function onTransitionGradientPicked(path) { panel.set("gradient", path) }
    }

    readonly property bool head: pick ? pick.head === true : true
    readonly property bool video: clip.isVideo !== false
    readonly property bool paired: (head ? clip.hasPrev : clip.hasNext) === true
    readonly property string type: head ? (clip.transInType || "") : (clip.transOutType || "")
    readonly property real frames: head ? (clip.transIn || 0) : (clip.transOut || 0)
    readonly property var settings: type !== "" ? timeline.transitionSettings(type) : []
    readonly property var values: (head ? clip.transInSettings : clip.transOutSettings) || ({})
    readonly property var types: video ? Ui.videoTransitions : Ui.audioTransitions
    readonly property int alignment: Number(values.alignment || 0)
    // Frames of the transition before the cut, and where it starts.
    readonly property real lead: editRevision >= 0 && pick && paired ? timeline.transitionLead(pick.clipId, head) : 0
    readonly property real cut: head ? (clip.start || 0) : (clip.start || 0) + (clip.length || 0)
    readonly property real first: paired ? cut - lead : head ? cut : cut - frames
    readonly property var handles: editRevision >= 0 && pick && paired ? timeline.transitionHandles(pick.clipId, head) : ({})
    readonly property int repeated: handles.frames ? handles.outgoing.repeated + handles.incoming.repeated : 0

    // Ease In and Ease Out, for the transitions that take them.
    readonly property bool eases: type !== "" && video && timeline.transitionEases(type)
    readonly property real easeFallback: type !== "" ? timeline.transitionEaseDefault(type) : 0
    readonly property real easeIn: values.easeIn !== undefined ? Number(values.easeIn) : easeFallback
    readonly property real easeOut: values.easeOut !== undefined ? Number(values.easeOut) : easeFallback
    readonly property var curve: type !== "" && (eases || !video) ? timeline.transitionCurve(type, easeIn, easeOut, 64) : []

    // The settings as rows: an X and a Y of one point share a row.
    readonly property var rows: {
        const out = []
        for (const entry of settings) {
            if (entry.key === "centerY" && out.length && out[out.length - 1].pair)
                continue
            if (entry.key === "centerX" && settings.some(e => e.key === "centerY"))
                out.push({ pair: true, key: "center", label: String(entry.label).replace(/ X$/, ""), x: entry, y: settings.find(e => e.key === "centerY") })
            else
                out.push(entry)
        }
        return out
    }
    function valueOf(entry) { return values[entry.key] !== undefined ? values[entry.key] : entry.defaultValue }
    function set(key, value) { if (pick) timeline.setClipTransitionSetting(pick.clipId, head, key, value) }
    function setDuration(frames) { if (pick) timeline.setClipTransition(pick.clipId, head, Math.max(1, Math.round(frames)), type) }
    function resetAll() {
        timeline.beginGesture()
        for (const key of Object.keys(values))
            if (key !== "alignment" && key !== "lead")
                set(key, undefined)
        timeline.endGesture()
    }
    function previewUrl(at) {
        if (!pick || revision < 0 || !video || !visible)
            return ""
        return timeline.transitionPreviewUrl(pick.clipId, head, at, actualSources)
    }

    // The lanes' ground, right of the split, as under a clip's properties.
    Rectangle {
        x: panel.leftWidth
        width: panel.laneWidth
        height: parent.height
        visible: panel.laneWidth > 0
        color: Style.panelAlt
        Rectangle { width: 1; height: parent.height; color: Style.border }
    }

    component Twirl: IconButton {
        property bool opened: false
        width: 18
        height: 18
        icon: opened ? "chevronDown" : "chevronRight"
        iconSize: 13
        tint: Style.text
    }
    // One property row: twirl, name, value, reset at the split.
    component PropertyLine: Item {
        id: line
        property int indent: 1
        property string label
        property bool twirls: false
        property bool opened: false
        property bool resettable: false
        property string resetTip: qsTr("Reset Parameter")
        default property alias content: slot.data
        signal twirled()
        signal reset()
        width: panel.leftWidth
        height: 24
        Twirl {
            x: 4 + line.indent * 14
            anchors.verticalCenter: parent.verticalCenter
            visible: line.twirls
            opened: line.opened
            onClicked: line.twirled()
        }
        Text {
            x: 24 + line.indent * 14
            width: Math.max(20, slot.x - x - 6)
            anchors.verticalCenter: parent.verticalCenter
            text: line.label
            color: Style.text
            font.family: Style.font
            font.pixelSize: Style.body
            elide: Text.ElideRight
        }
        Item {
            id: slot
            x: Math.min(150, line.width * 0.42)
            width: Math.max(20, line.width - x - 30)
            height: parent.height
        }
        IconButton {
            x: line.width - 26
            anchors.verticalCenter: parent.verticalCenter
            visible: line.resettable
            icon: "resetArrow"
            iconSize: 15
            tip: line.resetTip
            onClicked: line.reset()
        }
    }

    Flickable {
        id: scroller
        anchors.fill: parent
        contentHeight: column.height + 12
        clip: true
        WheelScroller {}
        Column {
            id: column
            width: parent.width

            // ---- The top: preview, Duration, Alignment and the cut's timeline ----
            Item {
                id: top
                width: parent.width
                height: 112
                // Plays the transition through the small picture, once.
                property real playAt: 0.5
                NumberAnimation {
                    id: playback
                    target: top
                    property: "playAt"
                    from: 0
                    to: 1
                    duration: Math.max(600, panel.frames / Math.max(1, timeline.fps) * 1000)
                    onStopped: top.playAt = 0.5
                }
                IconButton {
                    id: playButton
                    objectName: "ecTransitionPlay"
                    x: 8
                    y: 8
                    width: 20
                    height: 20
                    visible: panel.video
                    icon: playback.running ? "stop" : "play"
                    iconSize: 14
                    tip: qsTr("Play the transition")
                    onClicked: playback.running ? playback.stop() : playback.start()
                }
                Rectangle {
                    id: thumb
                    x: 34
                    y: 8
                    width: 96
                    height: 54
                    visible: panel.video
                    color: "black"
                    border.color: Style.border
                    Image {
                        objectName: "transitionPreview"
                        anchors.fill: parent
                        anchors.margins: 1
                        fillMode: Image.PreserveAspectFit
                        cache: false
                        retainWhileLoading: true
                        source: panel.previewUrl(Math.round(top.playAt * 24) / 24)
                    }
                }
                // An audio transition has no picture: its name stands there.
                Icon {
                    x: 12
                    y: 14
                    visible: !panel.video
                    name: "transition"
                    size: 22
                    color: Style.textDim
                }
                Column {
                    x: panel.video ? 142 : 46
                    y: 10
                    spacing: 6
                    Row {
                        spacing: 8
                        height: 20
                        Text { width: 70; horizontalAlignment: Text.AlignRight; anchors.verticalCenter: parent.verticalCenter; text: qsTr("Duration"); color: Style.text; font.family: Style.font; font.pixelSize: Style.body }
                        HotNumber {
                            objectName: "ecTransitionDuration"
                            anchors.verticalCenter: parent.verticalCenter
                            value: panel.frames
                            from: 1
                            to: 100000
                            step: 0.25
                            format: (v) => timeline.timecode(Math.round(v))
                            parse: (text) => { const f = timeline.parseTimecode(text, -1); return f > 0 ? f : NaN }
                            onEdited: (v) => panel.setDuration(v)
                        }
                    }
                    Row {
                        spacing: 8
                        height: 24
                        Text { width: 70; horizontalAlignment: Text.AlignRight; anchors.verticalCenter: parent.verticalCenter; text: qsTr("Alignment:"); color: panel.paired ? Style.text : Style.textFaint; font.family: Style.font; font.pixelSize: Style.body }
                        PComboBox {
                            objectName: "ecTransitionAlignment"
                            width: Math.max(90, Math.min(150, panel.leftWidth - parent.parent.x - 90))
                            // At a clip's free end there is nothing to align to:
                            // it starts (or ends) at the clip's edge.
                            enabled: panel.paired
                            model: panel.paired ? [qsTr("Center at Cut"), qsTr("Start at Cut"), qsTr("End at Cut"), qsTr("Custom Start")]
                                                : [panel.head ? qsTr("Start at Cut") : qsTr("End at Cut")]
                            currentIndex: panel.paired ? panel.alignment : 0
                            onActivated: (index) => {
                                if (!panel.paired)
                                    return
                                timeline.beginGesture()
                                if (index === 3)
                                    panel.set("lead", timeline.transitionLead(panel.pick.clipId, panel.head))
                                panel.set("alignment", index)
                                timeline.endGesture()
                            }
                        }
                    }
                }
                PCheckBox {
                    x: 6
                    y: 70
                    visible: panel.video
                    text: qsTr("Show Actual Sources")
                    checked: panel.actualSources
                    onToggled: panel.actualSources = checked
                }
                Text {
                    x: panel.video ? 180 : 46
                    y: 75
                    width: panel.leftWidth - x - 8
                    visible: panel.repeated > 0
                    text: qsTr("Insufficient media: %n frame(s) repeated", "", panel.repeated)
                    color: Style.warning
                    font.family: Style.font
                    font.pixelSize: Style.small
                    elide: Text.ElideRight
                }

                // The cut's timeline: the outgoing clip (A), the transition
                // (fx) and the incoming clip (B). Drag the transition's ends
                // to change its duration, its middle to slide it across the
                // cut; the ruler moves the playhead.
                Item {
                    id: cutLane
                    objectName: "transitionHandleDiagram"
                    x: panel.leftWidth
                    width: panel.laneWidth
                    height: parent.height
                    visible: panel.laneWidth > 60
                    clip: true
                    property bool dragging: false
                    // The frames shown, held still while a drag runs (the
                    // transition would rescale under the pointer).
                    property real from: 0
                    property real to: 1
                    function refit() {
                        const pad = Math.max(8, panel.frames * 1.25)
                        from = panel.first - pad
                        to = panel.first + panel.frames + pad
                    }
                    readonly property real inset: 18
                    readonly property real ppf: Math.max(0.01, (width - inset) / Math.max(1, to - from))
                    function xOf(frame) { return inset + (frame - from) * ppf }
                    readonly property color clipColor: panel.video ? Qt.darker(Style.videoClip, 1.9) : Style.audioClip
                    readonly property bool hasA: panel.paired || !panel.head
                    readonly property bool hasB: panel.paired || panel.head
                    readonly property real rowHeight: 18
                    readonly property real rowsTop: 24

                    // Ruler.
                    Rectangle { x: cutLane.inset; width: parent.width; height: 20; color: Style.header }
                    Text {
                        x: cutLane.inset + 4
                        y: 3
                        text: timeline.timecode(Math.max(0, Math.round(cutLane.from)))
                        color: Style.textDim
                        font.family: Style.font
                        font.pixelSize: Style.small - 1
                    }
                    Text {
                        readonly property real at: cutLane.xOf(panel.cut)
                        x: at + 4
                        y: 3
                        visible: at > cutLane.inset + 70 && at < cutLane.width - 60 && panel.paired
                        text: timeline.timecode(Math.round(panel.cut))
                        color: Style.textDim
                        font.family: Style.font
                        font.pixelSize: Style.small - 1
                    }
                    Rectangle { x: cutLane.xOf(panel.cut); y: 12; width: 1; height: 8; color: Style.textFaint }
                    MouseArea {
                        x: cutLane.inset
                        width: parent.width - x
                        height: 20
                        function seek(mx) { program.seek(Math.max(0, Math.round(cutLane.from + mx / cutLane.ppf))) }
                        onPressed: (event) => seek(event.x)
                        onPositionChanged: (event) => { if (pressed) seek(event.x) }
                    }
                    // Row names.
                    Repeater {
                        model: ["A", "fx", "B"]
                        Text {
                            required property string modelData
                            required property int index
                            x: 0
                            width: cutLane.inset
                            y: cutLane.rowsTop + index * (cutLane.rowHeight + 2) + 2
                            horizontalAlignment: Text.AlignHCenter
                            text: modelData
                            color: Style.textDim
                            font.family: Style.font
                            font.italic: index === 1
                            font.pixelSize: Style.small
                        }
                    }
                    Item {
                        x: cutLane.inset
                        y: cutLane.rowsTop
                        width: parent.width - x
                        height: 3 * (cutLane.rowHeight + 2)
                        clip: true
                        // A: its frames up to the cut, the handle it has past
                        // it under the transition, and what it lacks (held).
                        Item {
                            visible: cutLane.hasA
                            height: cutLane.rowHeight
                            width: parent.width
                            readonly property real cutX: cutLane.xOf(panel.cut) - cutLane.inset
                            readonly property real past: panel.paired ? panel.frames - panel.lead : 0
                            readonly property real have: panel.handles.frames ? panel.handles.outgoing.available : past
                            Rectangle { width: Math.max(0, parent.cutX); height: parent.height; color: cutLane.clipColor }
                            Rectangle { x: parent.cutX; width: Math.max(0, parent.have * cutLane.ppf); height: parent.height; color: Qt.alpha(cutLane.clipColor, 0.45) }
                            Rectangle { x: parent.cutX + parent.have * cutLane.ppf; width: Math.max(0, (parent.past - parent.have) * cutLane.ppf); height: parent.height; color: Qt.alpha(Style.warning, 0.7) }
                            Text {
                                x: 4
                                width: Math.max(0, parent.cutX - 8)
                                anchors.verticalCenter: parent.verticalCenter
                                text: panel.paired ? (panel.handles.frames ? panel.handles.outgoing.name : "") : (panel.clip.name || "")
                                color: "white"
                                font.family: Style.font
                                font.pixelSize: Style.small
                                elide: Text.ElideRight
                            }
                        }
                        // B: its handle before the cut, then its frames.
                        Item {
                            visible: cutLane.hasB
                            y: 2 * (cutLane.rowHeight + 2)
                            height: cutLane.rowHeight
                            width: parent.width
                            readonly property real cutX: cutLane.xOf(panel.cut) - cutLane.inset
                            readonly property real before: panel.paired ? panel.lead : 0
                            readonly property real have: panel.handles.frames ? panel.handles.incoming.available : before
                            Rectangle { x: parent.cutX; width: Math.max(0, parent.width - x); height: parent.height; color: cutLane.clipColor }
                            Rectangle { x: parent.cutX - parent.have * cutLane.ppf; width: Math.max(0, parent.have * cutLane.ppf); height: parent.height; color: Qt.alpha(cutLane.clipColor, 0.45) }
                            Rectangle { x: parent.cutX - parent.before * cutLane.ppf; width: Math.max(0, (parent.before - parent.have) * cutLane.ppf); height: parent.height; color: Qt.alpha(Style.warning, 0.7) }
                            Text {
                                x: parent.cutX + 4
                                width: Math.max(0, parent.width - x - 4)
                                anchors.verticalCenter: parent.verticalCenter
                                text: panel.paired ? (panel.handles.frames ? panel.handles.incoming.name : "") : (panel.clip.name || "")
                                color: "white"
                                font.family: Style.font
                                font.pixelSize: Style.small
                                elide: Text.ElideRight
                            }
                        }
                        // fx: the transition itself.
                        Rectangle {
                            id: fxBox
                            objectName: "ecTransitionBox"
                            x: cutLane.xOf(panel.first) - cutLane.inset
                            y: cutLane.rowHeight + 2
                            width: Math.max(4, panel.frames * cutLane.ppf)
                            height: cutLane.rowHeight
                            color: Qt.rgba(0.80, 0.80, 0.86, 0.55)
                            border.color: "white"
                            // The ramp, as on the timeline's box.
                            Canvas {
                                id: laneRamp
                                anchors.fill: parent
                                anchors.margins: 1
                                visible: cutLane.visible
                                readonly property var curve: panel.curve
                                readonly property bool falling: !panel.paired && !panel.head
                                onCurveChanged: if (visible) requestPaint()
                                onFallingChanged: if (visible) requestPaint()
                                onWidthChanged: if (visible) requestPaint()
                                onVisibleChanged: if (visible) requestPaint()
                                onPaint: {
                                    const ctx = getContext("2d")
                                    ctx.reset()
                                    const c = curve, n = c.length - 1
                                    ctx.beginPath()
                                    if (n < 1) {
                                        ctx.moveTo(0, height)
                                        ctx.lineTo(width, 0)
                                    } else {
                                        for (let i = 0; i <= n; ++i) {
                                            const y = (1 - c[falling ? n - i : i]) * height
                                            if (i === 0) ctx.moveTo(0, y)
                                            else ctx.lineTo(i / n * width, y)
                                        }
                                    }
                                    ctx.lineTo(width, height)
                                    ctx.lineTo(0, height)
                                    ctx.closePath()
                                    ctx.fillStyle = "rgba(255, 255, 255, 0.8)"
                                    ctx.fill()
                                }
                            }
                            // The middle slides it across the cut (a custom start).
                            MouseArea {
                                anchors.fill: parent
                                anchors.leftMargin: 5
                                anchors.rightMargin: 5
                                enabled: panel.paired
                                cursorShape: enabled ? Qt.OpenHandCursor : Qt.ArrowCursor
                                preventStealing: true
                                property real pressX
                                property real startLead
                                onPressed: (event) => {
                                    pressX = mapToItem(cutLane, event.x, 0).x
                                    startLead = panel.lead
                                    cutLane.dragging = true
                                    timeline.beginGesture()
                                }
                                onPositionChanged: (event) => {
                                    if (!pressed)
                                        return
                                    const moved = Math.round((mapToItem(cutLane, event.x, 0).x - pressX) / cutLane.ppf)
                                    const lead = Math.max(0, Math.min(panel.frames, startLead - moved))
                                    if (lead === panel.lead)
                                        return
                                    panel.set("lead", lead)
                                    if (panel.alignment !== 3)
                                        panel.set("alignment", 3)
                                }
                                onReleased: { timeline.endGesture(); cutLane.dragging = false; cutLane.refit() }
                                onCanceled: { timeline.endGesture(); cutLane.dragging = false; cutLane.refit() }
                            }
                            // Either end changes the duration.
                            Repeater {
                                model: 2
                                MouseArea {
                                    id: endGrip
                                    required property int index
                                    readonly property bool atStart: index === 0
                                    x: atStart ? -3 : fxBox.width - 4
                                    width: 7
                                    height: fxBox.height
                                    cursorShape: Qt.SizeHorCursor
                                    Component.onCompleted: if (typeof trimCursors !== "undefined") trimCursors.apply(endGrip, "trim", atStart)
                                    preventStealing: true
                                    property real pressX
                                    property real startFrames
                                    onPressed: (event) => {
                                        pressX = mapToItem(cutLane, event.x, 0).x
                                        startFrames = panel.frames
                                        cutLane.dragging = true
                                        timeline.beginGesture()
                                    }
                                    onPositionChanged: (event) => {
                                        if (!pressed)
                                            return
                                        const dx = (mapToItem(cutLane, event.x, 0).x - pressX) / cutLane.ppf
                                        // Centered, it grows on both sides of the cut.
                                        const scale = panel.paired && panel.alignment === 0 ? 2 : 1
                                        const frames = Math.max(1, Math.round(startFrames + (atStart ? -dx : dx) * scale))
                                        if (frames !== panel.frames)
                                            panel.setDuration(frames)
                                    }
                                    onReleased: { timeline.endGesture(); cutLane.dragging = false; cutLane.refit() }
                                    onCanceled: { timeline.endGesture(); cutLane.dragging = false; cutLane.refit() }
                                }
                            }
                        }
                        // The cut.
                        Rectangle { visible: panel.paired; x: cutLane.xOf(panel.cut) - cutLane.inset; width: 1; height: parent.height; color: Qt.rgba(1, 1, 1, 0.55) }
                    }
                    // The playhead, while it is in view here.
                    Rectangle {
                        readonly property real at: cutLane.visible ? cutLane.xOf(program.position) : -1
                        visible: at >= cutLane.inset && at <= cutLane.width
                        x: at
                        width: 1
                        height: parent.height
                        color: Style.playhead
                    }
                }
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
            }

            // ---- The transition as an effect ----
            Item {
                width: parent.width
                height: 28
                Twirl { x: 4; anchors.verticalCenter: parent.verticalCenter; opened: panel.open.group; onClicked: panel.toggle("group") }
                Text { id: fxMark; x: 24; anchors.verticalCenter: parent.verticalCenter; text: "fx"; color: Style.textDim; font.family: Style.font; font.italic: true; font.pixelSize: Style.body }
                Text {
                    x: 44
                    width: panel.leftWidth - x - 34
                    anchors.verticalCenter: parent.verticalCenter
                    text: Ui.transitionName(panel.type)
                    color: Style.strong
                    font.family: Style.font
                    font.pixelSize: Style.body + 1
                    elide: Text.ElideRight
                }
                IconButton {
                    objectName: "ecTransitionReset"
                    x: panel.leftWidth - 26
                    anchors.verticalCenter: parent.verticalCenter
                    icon: "resetArrow"
                    iconSize: 17
                    tip: qsTr("Reset Effect")
                    onClicked: panel.resetAll()
                }
            }
            Column {
                width: parent.width
                visible: panel.open.group

                // Transition Timing: how far along it begins and ends, with
                // the A and B pictures at those points.
                PropertyLine {
                    visible: panel.video
                    label: qsTr("Transition Timing")
                    twirls: true
                    opened: panel.open.timing
                    onTwirled: panel.toggle("timing")
                    resettable: panel.values.start !== undefined || panel.values.end !== undefined
                    onReset: { timeline.beginGesture(); panel.set("start", undefined); panel.set("end", undefined); timeline.endGesture() }
                }
                Loader {
                    width: panel.leftWidth
                    active: panel.video && panel.open.timing && panel.visible
                    visible: active
                    sourceComponent: Item {
                        height: timingRow.height + 12
                        Row {
                            id: timingRow
                            x: 52
                            y: 4
                            spacing: 14
                            Repeater {
                                model: [{ key: "start", label: qsTr("Start"), fallback: 0 }, { key: "end", label: qsTr("End"), fallback: 100 }]
                                delegate: Column {
                                    id: previewColumn
                                    required property var modelData
                                    required property int index
                                    readonly property real percent: panel.values[modelData.key] !== undefined ? Number(panel.values[modelData.key]) : modelData.fallback
                                    spacing: 4
                                    Rectangle {
                                        width: 128
                                        height: 72
                                        color: "black"
                                        border.color: Style.border
                                        Image {
                                            id: previewImage
                                            objectName: "transitionPreview" + previewColumn.index
                                            anchors.fill: parent
                                            anchors.margins: 1
                                            fillMode: Image.PreserveAspectFit
                                            cache: false
                                            retainWhileLoading: true
                                            source: panel.previewUrl(previewColumn.index)
                                            // The transition's center (or focus), dragged on
                                            // the picture as Premiere's handle; set on release.
                                            readonly property bool hasCenter: panel.settings.some(e => e.key === "centerX")
                                            readonly property real offsetX: (width - paintedWidth) / 2
                                            readonly property real offsetY: (height - paintedHeight) / 2
                                            Rectangle {
                                                objectName: "transitionCenterHandle" + previewColumn.index
                                                visible: previewImage.hasCenter && previewImage.paintedWidth > 0
                                                property real cx: centerDrag.pressed ? centerDrag.cx : Number(panel.values.centerX !== undefined ? panel.values.centerX : 50)
                                                property real cy: centerDrag.pressed ? centerDrag.cy : Number(panel.values.centerY !== undefined ? panel.values.centerY : 50)
                                                width: 11; height: 11; radius: 5.5
                                                x: previewImage.offsetX + cx / 100 * previewImage.paintedWidth - width / 2
                                                y: previewImage.offsetY + cy / 100 * previewImage.paintedHeight - height / 2
                                                color: "transparent"
                                                border.color: "white"
                                                border.width: 1.5
                                                Rectangle { anchors.centerIn: parent; width: 3; height: 3; radius: 1.5; color: Style.accent }
                                            }
                                            MouseArea {
                                                id: centerDrag
                                                enabled: previewImage.hasCenter
                                                anchors.fill: parent
                                                cursorShape: enabled ? Qt.CrossCursor : Qt.ArrowCursor
                                                property real cx: 50
                                                property real cy: 50
                                                function track(mx, my) {
                                                    cx = Math.round(Math.max(0, Math.min(100, (mx - previewImage.offsetX) / Math.max(1, previewImage.paintedWidth) * 100)))
                                                    cy = Math.round(Math.max(0, Math.min(100, (my - previewImage.offsetY) / Math.max(1, previewImage.paintedHeight) * 100)))
                                                }
                                                onPressed: (mouse) => track(mouse.x, mouse.y)
                                                onPositionChanged: (mouse) => track(mouse.x, mouse.y)
                                                onReleased: timeline.setClipTransitionCenter(panel.pick.clipId, panel.head, cx, cy)
                                            }
                                        }
                                    }
                                    Row {
                                        spacing: 6
                                        Text { text: previewColumn.modelData.label; color: Style.text; font.family: Style.font; font.pixelSize: Style.small }
                                        Text { text: Math.round(previewSlider.value) + "%"; color: Style.accentInk; font.family: Style.font; font.pixelSize: Style.small }
                                    }
                                    PSlider {
                                        id: previewSlider
                                        width: 128
                                        from: 0
                                        to: 100
                                        value: previewColumn.percent
                                        onPressedChanged: if (!pressed && Math.round(value) !== previewColumn.percent) panel.set(previewColumn.modelData.key, Math.round(value))
                                    }
                                }
                            }
                        }
                    }
                }
                PropertyLine {
                    visible: panel.paired && panel.alignment === 3
                    indent: 2
                    label: qsTr("Start Before Cut")
                    HotNumber {
                        anchors.verticalCenter: parent.verticalCenter
                        value: Number(panel.values.lead || 0)
                        from: 0; to: panel.frames; step: 0.25; decimals: 0; suffix: qsTr(" frames")
                        onEdited: (v) => panel.set("lead", Math.round(v))
                    }
                }
                Item {
                    width: panel.leftWidth
                    height: 30
                    visible: timeline.canSurprise(panel.type)
                    PButton {
                        objectName: "ecTransitionSurprise"
                        anchors.centerIn: parent
                        compact: true
                        height: 22
                        text: qsTr("Surprise Me!")
                        onClicked: timeline.surpriseTransition(panel.pick.clipId, panel.head)
                    }
                }

                // The Visual Curve Editor: the transition's progress over its
                // duration, shaped by Ease In and Ease Out. Drag the handles
                // (or the numbers below). An audio fade shows its gain curves.
                PropertyLine {
                    visible: panel.curve.length > 0
                    label: panel.video ? qsTr("Visual Curve Editor") : qsTr("Fade Curve")
                    twirls: true
                    opened: panel.open.curve
                    onTwirled: panel.toggle("curve")
                }
                PropertyLine {
                    visible: panel.curve.length > 0 && panel.open.curve
                    indent: 2
                    label: qsTr("Curve Graph")
                    twirls: true
                    opened: panel.open.graph
                    onTwirled: panel.toggle("graph")
                    resettable: panel.eases && (panel.values.easeIn !== undefined || panel.values.easeOut !== undefined)
                    onReset: { timeline.beginGesture(); panel.set("easeIn", undefined); panel.set("easeOut", undefined); timeline.endGesture() }
                }
                Loader {
                    width: panel.leftWidth
                    active: panel.curve.length > 0 && panel.open.curve && panel.open.graph && panel.visible
                    visible: active
                    sourceComponent: Item {
                        id: graph
                        objectName: "ecTransitionCurve"
                        height: 150
                        readonly property real gLeft: 10
                        readonly property real gRight: width - 10
                        readonly property real gTop: 10
                        readonly property real gBottom: height - 10
                        readonly property real span: gRight - gLeft
                        // The handles: Ease In reaches right from the start along
                        // the floor, Ease Out left from the end along the ceiling.
                        readonly property real inX: gLeft + panel.easeIn / 100 * span
                        readonly property real outX: gRight - panel.easeOut / 100 * span
                        Canvas {
                            id: graphCanvas
                            anchors.fill: parent
                            readonly property var curve: panel.curve
                            readonly property real inX: graph.inX
                            readonly property real outX: graph.outX
                            onCurveChanged: requestPaint()
                            onInXChanged: requestPaint()
                            onOutXChanged: requestPaint()
                            onWidthChanged: requestPaint()
                            onPaint: {
                                const ctx = getContext("2d")
                                ctx.reset()
                                const l = graph.gLeft, r = graph.gRight, t = graph.gTop, b = graph.gBottom
                                // The floor (nothing of the incoming picture) and
                                // the ceiling (all of it).
                                ctx.lineWidth = 1
                                ctx.strokeStyle = "rgba(122, 165, 240, 0.55)"
                                ctx.beginPath()
                                ctx.moveTo(0, Math.round(t) + 0.5); ctx.lineTo(width, Math.round(t) + 0.5)
                                ctx.moveTo(0, Math.round(b) + 0.5); ctx.lineTo(width, Math.round(b) + 0.5)
                                ctx.stroke()
                                const c = curve, n = c.length - 1
                                if (n < 1)
                                    return
                                const trace = (mirror) => {
                                    ctx.beginPath()
                                    for (let i = 0; i <= n; ++i) {
                                        const x = l + i / n * (r - l), y = b - c[mirror ? n - i : i] * (b - t)
                                        if (i === 0) ctx.moveTo(x, y)
                                        else ctx.lineTo(x, y)
                                    }
                                    ctx.stroke()
                                }
                                if (!panel.video) {
                                    // The outgoing side's gain, fainter.
                                    ctx.lineWidth = 1.5
                                    ctx.strokeStyle = "rgba(122, 165, 240, 0.45)"
                                    trace(true)
                                }
                                if (panel.eases) {
                                    ctx.lineWidth = 1
                                    ctx.strokeStyle = "rgba(255, 255, 255, 0.35)"
                                    ctx.beginPath()
                                    ctx.moveTo(l, b); ctx.lineTo(inX, b)
                                    ctx.moveTo(r, t); ctx.lineTo(outX, t)
                                    ctx.stroke()
                                }
                                ctx.lineWidth = 2
                                ctx.strokeStyle = "#7aa5f0"
                                trace(false)
                            }
                        }
                        Repeater {
                            model: panel.eases ? 2 : 0
                            Rectangle {
                                id: knob
                                required property int index
                                readonly property bool isIn: index === 0
                                objectName: isIn ? "ecEaseInHandle" : "ecEaseOutHandle"
                                x: (isIn ? graph.inX : graph.outX) - width / 2
                                y: (isIn ? graph.gBottom : graph.gTop) - height / 2
                                width: 9
                                height: 9
                                radius: 4.5
                                color: knobMouse.pressed || knobMouse.containsMouse ? "white" : "#7aa5f0"
                                border.color: Qt.rgba(0, 0, 0, 0.6)
                                MouseArea {
                                    id: knobMouse
                                    anchors.fill: parent
                                    anchors.margins: -6
                                    hoverEnabled: true
                                    cursorShape: Qt.SizeHorCursor
                                    preventStealing: true
                                    onPressed: timeline.beginGesture()
                                    onPositionChanged: (event) => {
                                        if (!pressed)
                                            return
                                        const at = mapToItem(graph, event.x, 0).x
                                        const raw = knob.isIn ? (at - graph.gLeft) / graph.span : (graph.gRight - at) / graph.span
                                        const value = Math.round(Math.max(0, Math.min(1, raw)) * 1000) / 10
                                        if (value !== (knob.isIn ? panel.easeIn : panel.easeOut))
                                            panel.set(knob.isIn ? "easeIn" : "easeOut", value)
                                    }
                                    onReleased: timeline.endGesture()
                                    onCanceled: timeline.endGesture()
                                }
                            }
                        }
                    }
                }
                Repeater {
                    model: panel.eases ? [{ key: "easeIn", label: qsTr("Ease In") }, { key: "easeOut", label: qsTr("Ease Out") }] : []
                    PropertyLine {
                        id: easeLine
                        required property var modelData
                        label: modelData.label
                        resettable: panel.values[modelData.key] !== undefined
                        onReset: panel.set(modelData.key, undefined)
                        HotNumber {
                            objectName: easeLine.modelData.key === "easeIn" ? "ecEaseIn" : "ecEaseOut"
                            anchors.verticalCenter: parent.verticalCenter
                            value: easeLine.modelData.key === "easeIn" ? panel.easeIn : panel.easeOut
                            resetValue: panel.easeFallback
                            from: 0; to: 100; step: 0.5; decimals: 1
                            onEdited: (v) => panel.set(easeLine.modelData.key, Math.round(v * 10) / 10)
                        }
                    }
                }
                PropertyLine {
                    label: qsTr("Type")
                    PComboBox {
                        objectName: "ecTransitionType"
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.min(180, parent.width)
                        model: panel.types.map(t => Ui.transitionName(t))
                        currentIndex: Math.max(0, panel.types.indexOf(panel.type))
                        onActivated: (index) => timeline.setClipTransition(panel.pick.clipId, panel.head, panel.frames, panel.types[index])
                    }
                }
                // The transition's own settings: focus, direction, border,
                // reverse, anti-aliasing, center and whatever else it has.
                Repeater {
                    model: panel.rows.length
                    PropertyLine {
                        id: settingLine
                        required property int index
                        readonly property var entry: panel.rows[index] || ({})
                        readonly property bool pair: entry.pair === true
                        readonly property var current: pair ? undefined : panel.valueOf(entry)
                        label: entry.label || ""
                        resettable: pair ? panel.values.centerX !== undefined || panel.values.centerY !== undefined : panel.values[entry.key] !== undefined
                        onReset: {
                            if (pair) {
                                timeline.beginGesture(); panel.set("centerX", undefined); panel.set("centerY", undefined); timeline.endGesture()
                            } else {
                                panel.set(entry.key, undefined)
                            }
                        }
                        // A point, in the sequence's pixels as Premiere shows it.
                        Row {
                            visible: settingLine.pair
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 12
                            Repeater {
                                model: settingLine.pair ? 2 : 0
                                HotNumber {
                                    required property int index
                                    readonly property var axis: index === 0 ? settingLine.entry.x : settingLine.entry.y
                                    readonly property real extent: index === 0 ? timeline.frameWidth : timeline.frameHeight
                                    value: Number(panel.valueOf(axis)) / 100 * extent
                                    from: 0; to: extent; step: 1; decimals: 1
                                    onEdited: (v) => panel.set(axis.key, Math.round(v / Math.max(1, extent) * 10000) / 100)
                                }
                            }
                        }
                        HotNumber {
                            visible: settingLine.entry.kind === "number"
                            anchors.verticalCenter: parent.verticalCenter
                            value: visible ? Number(settingLine.current) : 0
                            resetValue: settingLine.entry.defaultValue !== undefined && settingLine.entry.kind === "number" ? Number(settingLine.entry.defaultValue) : NaN
                            from: settingLine.entry.min !== undefined ? settingLine.entry.min : 0
                            to: settingLine.entry.max !== undefined ? settingLine.entry.max : 100
                            step: settingLine.entry.step || 1
                            decimals: settingLine.entry.decimals || 0
                            suffix: settingLine.entry.suffix || ""
                            onEdited: (v) => panel.set(settingLine.entry.key, v)
                        }
                        PComboBox {
                            visible: settingLine.entry.kind === "choice"
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.min(180, parent.width)
                            model: visible ? settingLine.entry.choices : []
                            currentIndex: visible ? Number(settingLine.current) : 0
                            onActivated: (index) => panel.set(settingLine.entry.key, index)
                        }
                        PCheckBox {
                            visible: settingLine.entry.kind === "bool"
                            anchors.verticalCenter: parent.verticalCenter
                            text: ""
                            checked: settingLine.current === true || settingLine.current === "true"
                            onToggled: panel.set(settingLine.entry.key, checked)
                        }
                        ColorSwatch {
                            visible: settingLine.entry.kind === "color"
                            anchors.verticalCenter: parent.verticalCenter
                            value: visible ? String(settingLine.current) : "#000000"
                            dropperPurpose: visible ? "swatch:transition:" + settingLine.entry.key : ""
                            onEdited: (v) => panel.set(settingLine.entry.key, v)
                        }
                        Row {
                            visible: settingLine.entry.kind === "file"
                            spacing: 6
                            anchors.verticalCenter: parent.verticalCenter
                            Text {
                                width: 90
                                anchors.verticalCenter: parent.verticalCenter
                                text: settingLine.current ? String(settingLine.current).split("/").pop() : qsTr("(built-in ramp)")
                                color: Style.textDim
                                font.family: Style.font
                                font.pixelSize: Style.small
                                elide: Text.ElideMiddle
                            }
                            PButton { compact: true; height: 22; text: qsTr("Select Image…"); onClicked: win.openFiles("transitionGradient", qsTr("Select Gradient Image"), false, qsTr("Images"), ["*.png", "*.jpg", "*.jpeg", "*.webp", "*.gif", "*.bmp", "*.tif", "*.tiff", "*.svg", "*.heic", "*.heif", "*.avif", "*.jxl", "*.tga", "*.ico", "*.icns", "*.psd", "*.exr", "*.dpx", "*.jp2"]) }
                        }
                    }
                }
            }
        }
    }
}
