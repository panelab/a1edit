import QtQuick
import A1Edit

// The bar under a monitor, as in Premiere: a tick ruler with the In/Out
// range, markers and the blue playhead tab, and under it the zoom bar.
// Drag the zoom bar's round ends to zoom the ruler in on part of the clip,
// the bar between them to pan, double-click it to see everything again.
Item {
    id: bar
    property var player
    property real inPoint: -1
    property real outPoint: -1
    property var markers: []
    // Double-click opens a sequence marker's dialog (not the Source's).
    property bool editMarkers: true
    property var notes: [] // review notes
    // Time Ruler Numbers (the monitor's wrench): timecodes above the ticks.
    property bool showNumbers: false
    signal scrubbed()
    // In or Out dragged on the ruler: the new range, and when the drag ends.
    signal rangeDragged(real inPoint, real outPoint)
    signal rangeDragDone()
    readonly property real total: Math.max(1, player ? player.duration : 1)
    readonly property real position: player ? player.position : 0

    // The part of the clip the ruler shows, as fractions of it.
    property real viewStart: 0
    property real viewEnd: 1
    readonly property real span: Math.max(1e-6, viewEnd - viewStart)
    readonly property bool zoomed: viewStart > 0 || viewEnd < 1
    function xOf(frame) { return (frame / total - viewStart) / span * width }
    function frameAt(x) { return Math.round(Math.max(0, Math.min(1, viewStart + x / width * span)) * total) }

    // Playing past the shown part pages the ruler along.
    onPositionChanged: {
        if (!zoomed)
            return
        const f = position / total
        if (f > viewEnd || f < viewStart) {
            const start = Math.max(0, Math.min(1 - span, f - (f > viewEnd ? 0 : span)))
            viewEnd = start + span
            viewStart = start
        }
    }
    // An edit that changes the length keeps the zoomed stretch where it
    // is (the fractions rescaled); another clip or sequence shows it all.
    property real lastTotal: total
    onTotalChanged: {
        const k = lastTotal / total
        lastTotal = total
        if (viewStart === 0 && viewEnd === 1)
            return
        const span = Math.min(1, (viewEnd - viewStart) * k)
        const start = Math.max(0, Math.min(1 - span, viewStart * k))
        viewStart = start
        viewEnd = start + span
    }
    onPlayerChanged: { viewStart = 0; viewEnd = 1 }

    implicitHeight: 40 + (showNumbers ? 12 : 0)
    readonly property int rulerHeight: 22 + (showNumbers ? 12 : 0)
    // Five timecodes across the shown part, as Premiere's numbers.
    Repeater {
        model: bar.showNumbers ? 5 : 0
        Text {
            required property int index
            readonly property real frame: Math.round((bar.viewStart + bar.span * index / 4) * bar.total)
            x: Math.max(0, Math.min(bar.width - width, bar.xOf(frame) - (index === 0 ? 0 : index === 4 ? width : width / 2)))
            y: 0
            // displayFormat: a switch to frames (Cmd-click a timecode) shows here too.
            text: bar.player ? (timeline.displayFormat, bar.player.timecode(frame)) : ""
            color: Style.textFaint
            font.family: Style.font
            font.pixelSize: Math.max(8, Style.small - 2)
            font.features: { "tnum": 1 }
        }
    }

    // ---- Ruler ----
    Item {
        id: ruler
        width: parent.width
        height: bar.rulerHeight
        clip: true

        Rectangle {
            visible: bar.inPoint >= 0 || bar.outPoint >= 0
            x: bar.xOf(Math.max(0, bar.inPoint))
            width: Math.max(2, bar.xOf(bar.outPoint >= 0 ? bar.outPoint : bar.total) - x)
            y: 10
            height: parent.height - 10
            color: Qt.alpha(Style.accent, 0.28)
        }
        // The In and Out marks' edges: drag one to move it, as in Premiere.
        Repeater {
            model: [0, 1]
            MouseArea {
                required property int modelData
                readonly property bool isIn: modelData === 0
                readonly property real at: isIn ? bar.inPoint : bar.outPoint
                objectName: isIn ? "miniInHandle" : "miniOutHandle"
                visible: at >= 0
                // 12 px each; when In and Out nearly meet, In takes the left
                // side and Out the right, so either can be pulled outward.
                readonly property bool crowded: bar.inPoint >= 0 && bar.outPoint >= 0 && Math.abs(bar.xOf(bar.outPoint) - bar.xOf(bar.inPoint)) < 12
                x: bar.xOf(at) - (crowded ? (isIn ? 12 : 0) : 6)
                y: 8
                width: 12
                height: ruler.height - 8
                z: 3
                hoverEnabled: true
                preventStealing: true
                cursorShape: Qt.SizeHorCursor
                onPositionChanged: (event) => {
                    if (!pressed)
                        return
                    const f = bar.frameAt(mapToItem(ruler, event.x, 0).x)
                    if (isIn)
                        bar.rangeDragged(Math.min(f, bar.outPoint >= 0 ? bar.outPoint - 1 : f), bar.outPoint)
                    else
                        bar.rangeDragged(bar.inPoint, Math.max(f, bar.inPoint >= 0 ? bar.inPoint + 1 : f))
                }
                onReleased: bar.rangeDragDone()
                onCanceled: bar.rangeDragDone()
            }
        }
        // A tick every `step` frames, a long one every fifth.
        readonly property real pxPerFrame: width / (bar.total * bar.span)
        readonly property int step: {
            const steps = [1, 2, 5, 10, 15, 30, 60, 150, 300, 600, 900, 1800, 3600, 9000, 18000, 36000, 108000]
            for (const s of steps)
                if (s * pxPerFrame >= 9)
                    return s
            return steps[steps.length - 1]
        }
        readonly property int first: Math.floor(bar.viewStart * bar.total / step)
        Repeater {
            // Rounded up to fifty, so a sequence growing by a clip moves the
            // ticks instead of making them all again; the spares hide.
            model: Math.min(400, Math.ceil((Math.ceil(ruler.width / Math.max(1, ruler.step * ruler.pxPerFrame)) + 2) / 50) * 50)
            Rectangle {
                required property int index
                readonly property int tick: ruler.first + index
                readonly property bool major: tick % 5 === 0
                visible: x <= ruler.width
                x: Math.round(bar.xOf(tick * ruler.step))
                y: ruler.height - height - 1
                width: 1
                height: major ? 9 : 5
                color: major ? Style.textDim : Style.textFaint
            }
        }
        // Window markers to the visible span + overscan (including spanning
        // duration markers) so long zoomed sequences don't instantiate hundreds
        // of off-screen delegates (#121).
        readonly property var visibleMarkers: {
            const all = bar.markers || []
            if (all.length <= 24 || bar.total <= 0)
                return all
            const span = Math.max(1, (bar.viewEnd - bar.viewStart) * bar.total)
            const pad = span * 0.25 + 8
            const lo = bar.viewStart * bar.total - pad
            const hi = bar.viewEnd * bar.total + pad
            return all.filter(m => {
                const start = m.frame || 0
                const end = start + Math.max(0, m.duration || 0)
                return end >= lo && start <= hi
            })
        }
        // Keyed on the marker's id: adding or moving one marker builds or
        // updates its flag only, not every flag.
        KeyedListModel { id: markerModel; keyProperty: "id"; values: ruler.visibleMarkers }
        Repeater {
            model: markerModel
            Item {
                required property var modelData
                x: bar.xOf(modelData.frame)
                y: 6
                Rectangle {
                    visible: modelData.duration > 0
                    y: 2
                    width: Math.max(2, bar.xOf(modelData.frame + modelData.duration) - bar.xOf(modelData.frame))
                    height: 4
                    color: Qt.alpha(Style.markerColor(modelData.color), 0.45)
                }
                Icon { x: -5; name: "marker"; size: 10; color: Style.markerColor(modelData.color) }
                // Click to go to it, double-click to edit it, as on the
                // timeline's ruler; its name on hover.
                MouseArea {
                    objectName: "miniMarker"
                    x: -6
                    width: 12
                    height: 12
                    z: 4
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: { if (bar.player) bar.player.seek(modelData.frame); bar.scrubbed() }
                    onDoubleClicked: if (bar.editMarkers) Ui.editMarker(modelData.frame)
                    Loader {
                        active: parent.containsMouse
                        sourceComponent: PTip {
                            visible: true
                            text: (modelData.name || qsTr("Marker")) + (modelData.comment ? "\n" + modelData.comment : "")
                        }
                    }
                }
            }
        }
        // The playhead: a rounded tab with a point, and its line.
        Item {
            x: Math.round(bar.xOf(bar.position))
            height: parent.height
            Rectangle { x: -0.5; y: 9; width: 1.5; height: parent.height - 9; color: Style.playhead }
            Rectangle { x: -6; y: 3; width: 12; height: 8; radius: 2; color: Style.playhead }
            Rectangle { x: -3.5; y: 7.5; width: 7; height: 7; rotation: 45; color: Style.playhead }
        }
        MouseArea {
            anchors.fill: parent
            preventStealing: true
            cursorShape: Qt.PointingHandCursor
            function seekTo(x) { if (bar.player) bar.player.scrub(bar.frameAt(x)) }
            onPressed: (event) => { bar.scrubbed(); seekTo(event.x) }
            onPositionChanged: (event) => seekTo(event.x)
            // Zoom by how far the wheel went (a trackpad sends many small
            // steps); a sideways swipe pans.
            onWheel: (wheel) => {
                const dx = wheel.pixelDelta.x !== 0 ? wheel.pixelDelta.x : wheel.angleDelta.x / 8
                const dy = wheel.pixelDelta.y !== 0 ? wheel.pixelDelta.y : wheel.angleDelta.y / 8
                if (Math.abs(dx) > Math.abs(dy)) {
                    const span = bar.viewEnd - bar.viewStart
                    const start = Math.max(0, Math.min(1 - span, bar.viewStart - dx / Math.max(1, width) * span))
                    bar.viewStart = start
                    bar.viewEnd = start + span
                    return
                }
                if (dy !== 0)
                    bar.zoomAround(wheel.x / width, Math.pow(0.8, dy / 15))
            }
        }
        ReviewNoteMarks {
            anchors.fill: parent
            notes: bar.notes
            xOf: (frame) => bar.xOf(frame)
            flagSize: 7
        }
    }

    function zoomAround(fraction, factor) {
        const at = viewStart + fraction * span
        const next = Math.max(Math.min(1, 30 / total), Math.min(1, span * factor))
        const start = Math.max(0, Math.min(1 - next, at - fraction * next))
        viewStart = start
        viewEnd = start + next
    }

    // ---- Zoom bar ----
    Item {
        id: zoomBar
        anchors { left: parent.left; right: parent.right; top: ruler.bottom; topMargin: 4 }
        height: 14
        readonly property real knob: 13
        readonly property real room: width - knob
        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width
            height: 8
            radius: 4
            color: Style.gray(0.17)
        }
        Rectangle {
            id: thumb
            x: bar.viewStart * zoomBar.room
            // Never narrower than its two knobs and a grip between them.
            width: Math.max(3 * zoomBar.knob, (bar.viewEnd - bar.viewStart) * zoomBar.room + zoomBar.knob)
            anchors.verticalCenter: parent.verticalCenter
            height: 12
            radius: 6
            color: thumbMouse.containsMouse || thumbMouse.pressed ? Style.gray(0.50) : Style.gray(0.42)
            MouseArea {
                id: thumbMouse
                anchors { fill: parent; leftMargin: zoomBar.knob; rightMargin: zoomBar.knob }
                hoverEnabled: true
                preventStealing: true
                property real pressX
                property real startFrom
                onPressed: (event) => { pressX = mapToItem(zoomBar, event.x, 0).x; startFrom = bar.viewStart }
                onPositionChanged: (event) => {
                    if (!pressed)
                        return
                    const span = bar.span
                    const start = Math.max(0, Math.min(1 - span, startFrom + (mapToItem(zoomBar, event.x, 0).x - pressX) / zoomBar.room))
                    bar.viewStart = start
                    bar.viewEnd = start + span
                }
                onDoubleClicked: { bar.viewStart = 0; bar.viewEnd = 1 }
            }
        }
        Repeater {
            model: 2
            Rectangle {
                id: knob
                required property int index
                readonly property bool first: index === 0
                x: first ? thumb.x : thumb.x + thumb.width - zoomBar.knob
                anchors.verticalCenter: parent.verticalCenter
                width: zoomBar.knob
                height: zoomBar.knob
                radius: width / 2
                color: Style.gray(0.13)
                border.width: 2
                border.color: knobMouse.containsMouse || knobMouse.pressed ? Style.strong : Style.text
                MouseArea {
                    id: knobMouse
                    anchors { fill: parent; margins: -3 }
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: Qt.SizeHorCursor
                    onPositionChanged: (event) => {
                        if (!pressed)
                            return
                        const f = Math.max(0, Math.min(1, (mapToItem(zoomBar, event.x, 0).x - zoomBar.knob / 2) / zoomBar.room))
                        const least = Math.min(1, 30 / bar.total)
                        if (knob.first)
                            bar.viewStart = Math.min(f, bar.viewEnd - least)
                        else
                            bar.viewEnd = Math.max(f, bar.viewStart + least)
                    }
                    onDoubleClicked: { bar.viewStart = 0; bar.viewEnd = 1 }
                }
            }
        }
    }
}
