import QtQuick
import A1Edit

// Timecode ruler: ticks, In/Out range, markers, and the playhead handle.
// Dragging in it scrubs.
Item {
    id: ruler
    property bool scrubShift: false
    property real ppf: 4
    property real offset: 0
    property real fps: 30
    property real inPoint: -1
    property real outPoint: -1
    property var markers: []
    property var notes: [] // review notes
    property real position: 0
    property real duration: 0
    // The In/Out bar while its ends or middle are dragged; -1 otherwise.
    property real dragIn: -1
    property real dragOut: -1
    // Exact fractional frame of the pointer during scrub so pixel-radius snap
    // never steals clicks from an adjacent frame when zoomed in.
    property real exactScrubFrame: -1
    property real hoverX: -1
    readonly property real shownIn: dragIn >= 0 ? dragIn : inPoint
    readonly property real shownOut: dragOut >= 0 ? dragOut : outPoint
    signal scrub(real frame)
    signal rangeMoved(real inFrame, real outFrame)
    signal revealPlayheadRequested()

    clip: true

    // Crisp studio dark-slate ruler surface with subtle top/bottom hairlines.
    Rectangle {
        anchors.fill: parent
        color: Style.light ? Style.panelAlt : Style.gray(0.090)
        Rectangle { anchors { left: parent.left; right: parent.right; top: parent.top } height: 1; color: Style.border }
        Rectangle { anchors { left: parent.left; right: parent.right; bottom: parent.bottom } height: 1; color: Style.line }
    }

    // Active 1-frame span highlight when zoomed in (Premiere-style frame focus band).
    Rectangle {
        visible: ruler.ppf >= 6
        x: Math.round(ruler.position * ruler.ppf - ruler.offset)
        y: 1
        width: Math.max(2, Math.round(ruler.ppf))
        height: parent.height - 3
        color: Qt.alpha(Style.playhead, 0.14)
        Rectangle {
            anchors { right: parent.right; top: parent.top; bottom: parent.bottom }
            width: 1
            color: Qt.alpha(Style.playhead, 0.25)
        }
    }

    // Ticks are scene-graph items, so scrolling moves them without
    // repainting anything.
    readonly property int nominal: Math.max(1, Math.round(fps))
    readonly property real major: {
        const units = [1, 2, 5, 10].filter(u => u < nominal)
        for (const s of [1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600])
            units.push(s * nominal)
        for (const u of units)
            if (u * ppf >= 96)
                return u
        return units[units.length - 1]
    }
    readonly property int parts: major === 1 ? 1 : major === 2 ? 2 : (major % 5 === 0 ? 5 : 4)
    readonly property real minor: major / parts
    readonly property real firstTick: Math.floor(offset / ppf / major) * major
    // Ticks are at least 18 px apart (a major tick spans 96 px or more, in
    // at most five parts), so a count from the width alone covers it at any
    // zoom. A count that followed the zoom made the Repeater rebuild every
    // tick and label on each zoom step; the spare ticks wait past the edge.
    readonly property int tickCount: Math.max(Math.ceil(width / 18) + 6, Math.ceil(width / (minor * ppf)) + parts + 1)

    Repeater {
        model: ruler.tickCount
        Rectangle {
            required property int index
            readonly property real frame: ruler.firstTick + index * ruler.minor
            readonly property bool isMajor: index % ruler.parts === 0
            readonly property bool isMid: !isMajor && ruler.parts === 4 && (index % 2 === 0)
            visible: x <= ruler.width
            x: Math.round(frame * ruler.ppf - ruler.offset)
            y: ruler.height - height - 2
            width: 1
            height: isMajor ? 10 : isMid ? 6 : 4
            color: isMajor ? Style.textDim : Qt.alpha(Style.textFaint, isMid ? 0.85 : 0.55)
            Text {
                // Sequence menu > Time Ruler Numbers hides them.
                visible: parent.isMajor && parent.visible && prefs.timelineRulerNumbers !== false
                x: 5
                y: -13
                // displayFormat: a format switch relabels at once.
                text: !visible ? "" : (timeline.displayFormat, timeline.audioDisplayFormat,
                                       timeline.audioUnits ? timeline.audioTimecode(parent.frame) : timeline.timecode(Math.round(parent.frame)))
                color: Style.textDim
                font.family: Style.font
                font.pixelSize: Math.max(9, Style.small - 1)
                font.features: { "tnum": 1 }
                renderType: Text.NativeRendering
            }
        }
    }

    // Refined In/Out range bar: clean top accent band with crisp end caps so
    // it never muddies the ruler background or tick readability.
    Rectangle {
        id: rangeBand
        visible: ruler.shownIn >= 0 || ruler.shownOut >= 0
        x: Math.max(0, ruler.shownIn) * ruler.ppf - ruler.offset
        y: 1
        width: Math.max(2, (ruler.shownOut >= 0 ? ruler.shownOut : ruler.duration) * ruler.ppf - ruler.offset - x)
        height: 9
        color: Qt.alpha(Style.accent, ruler.dragIn >= 0 ? 0.38 : 0.24)
        Rectangle {
            width: rangeMouse.activeMode === "in" ? 2 : 1.5
            height: ruler.height - 3
            color: rangeMouse.activeMode === "in" ? Style.strong : Qt.alpha(Style.accent, 0.92)
        }
        Rectangle {
            anchors.right: parent.right
            width: rangeMouse.activeMode === "out" ? 2 : 1.5
            height: ruler.height - 3
            color: rangeMouse.activeMode === "out" ? Style.strong : Qt.alpha(Style.accent, 0.92)
        }
        // The grip: three crisp short lines, lit under the pointer.
        Row {
            visible: rangeMouse.hasGrip
            anchors.centerIn: parent
            spacing: 2
            Repeater {
                model: 3
                Rectangle {
                    width: 1.5
                    height: 5
                    color: rangeMouse.activeMode === "move" ? "white" : Qt.rgba(1, 1, 1, 0.65)
                }
            }
        }
    }
    // The render bar, as Premiere's: green where a render preview plays,
    // yellow where effects run live, red where frames may drop until the
    // stretch is rendered (Enter renders In to Out), blue where a ProRes or
    // DNxHR preview or export copies untouched source (smart rendering).
    // Keyed on the count: an edit hands over a new list, and a Repeater on
    // the list itself rebuilt every segment (each with its tip and menu) on
    // every edit. Now segments stay and only follow their entry.
    readonly property var renderBar: previews.renderBar
    property var barPick: ({ from: 0, to: 0, state: "" })
    Repeater {
        model: ruler.renderBar.length
        Rectangle {
            id: segment
            required property int index
            readonly property var entry: ruler.renderBar[index] || ({ from: 0, to: 0, state: "" })
            x: entry.from * ruler.ppf - ruler.offset
            anchors.bottom: parent.bottom
            width: Math.max(1, (entry.to - entry.from) * ruler.ppf)
            height: 2
            opacity: 0.88
            color: entry.state === "rendered" ? Style.rendered : entry.state === "heavy" ? Style.renderHeavy
                 : entry.state === "smart" ? Style.renderSmart : Style.renderRealtime
            z: 4
            // Over the bar: double-click renders this stretch; right-click
            // for render and delete.
            MouseArea {
                id: barMouse
                anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                height: 7
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onPressed: (event) => {
                    if (event.button === Qt.RightButton) {
                        ruler.barPick = segment.entry
                        barMenu.popup()
                    } else {
                        event.accepted = false
                    }
                }
                onDoubleClicked: if (segment.entry.state !== "rendered") previews.render(segment.entry.from, segment.entry.to)
                // The tip is made while the pointer is over the segment.
                Loader {
                    active: barMouse.containsMouse
                    sourceComponent: PTip {
                        visible: true
                        text: segment.entry.state === "rendered" ? qsTr("Rendered preview: plays from the render file")
                            : segment.entry.state === "heavy" ? qsTr("Needs rendering for smooth playback; double-click to render")
                            : segment.entry.state === "smart" ? qsTr("Smart renders: previews and exports in the preview codec copy these frames from the source without re-encoding")
                            : qsTr("Plays in real time; double-click to render anyway")
                    }
                }
            }
        }
    }
    // One menu for every segment, about the one right-clicked.
    PMenu {
        id: barMenu
        PMenuItem { enabled: ruler.barPick.state !== "rendered" && !previews.busy; text: qsTr("Render This Section"); onTriggered: previews.render(ruler.barPick.from, ruler.barPick.to) }
        PMenuItem { enabled: ruler.barPick.state === "rendered"; text: qsTr("Delete Render Files Here"); onTriggered: previews.deleteRange(ruler.barPick.from, ruler.barPick.to) }
        PMenuSeparator {}
        PMenuItem { command: "sequence.renderInOut" }
        PMenuItem { command: "sequence.deleteRenderFiles" }
    }
    Rectangle {
        visible: previews.busy
        x: -ruler.offset
        anchors.bottom: parent.bottom
        width: Math.max(0, ruler.duration * ruler.ppf) * previews.progress
        height: 1
        color: Style.strong
        opacity: 0.6
    }
    // Hover ghost hairline + crisp frame preview readout on the ruler.
    readonly property real hoverFrame: hoverX >= 0
        ? Math.max(0, ruler.ppf >= 4 ? Math.floor((hoverX + ruler.offset) / ruler.ppf) : Math.round((hoverX + ruler.offset) / ruler.ppf))
        : -1
    Rectangle {
        visible: ruler.hoverX >= 0 && !rulerMouse.pressed
        x: Math.round(ruler.hoverFrame * ruler.ppf - ruler.offset)
        y: 1
        width: 1
        height: parent.height - 3
        color: Qt.alpha(Style.strong, 0.35)
        z: 2
    }
    Rectangle {
        id: hoverPill
        visible: ruler.hoverX >= 0 && ruler.width > 120
        readonly property real anchorX: Math.round((rulerMouse.pressed ? ruler.position : ruler.hoverFrame) * ruler.ppf - ruler.offset)
        x: Math.max(4, Math.min(ruler.width - width - 4, anchorX - width / 2))
        y: 2
        width: hoverPillText.implicitWidth + 10
        height: 14
        radius: 3
        color: Qt.alpha(Style.window, 0.92)
        border.width: 1
        border.color: rulerMouse.pressed ? Style.playhead : Style.line
        z: 15
        Text {
            id: hoverPillText
            anchors.centerIn: parent
            text: !hoverPill.visible ? "" : (timeline.displayFormat,
                  timeline.timecode(Math.round(rulerMouse.pressed ? ruler.position : ruler.hoverFrame)))
            color: rulerMouse.pressed ? Style.strong : Style.text
            font.family: Style.font
            font.pixelSize: 9
            font.features: { "tnum": 1 }
            renderType: Text.NativeRendering
        }
    }

    // Precision shield playhead handle (no spike poking above the cap).
    Item {
        z: 6
        x: Math.round(ruler.position * ruler.ppf - ruler.offset)
        height: parent.height
        Canvas {
            id: playheadCap
            x: -6
            y: ruler.height - 17
            width: 13
            height: 15
            property color fillCol: Style.playhead
            onFillColChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.clearRect(0, 0, width, height)
                ctx.beginPath()
                ctx.moveTo(1.5, 1)
                ctx.lineTo(11.5, 1)
                ctx.lineTo(11.5, 8.5)
                ctx.lineTo(6.5, 14)
                ctx.lineTo(1.5, 8.5)
                ctx.closePath()
                ctx.fillStyle = fillCol
                ctx.fill()
                ctx.lineWidth = 1
                ctx.strokeStyle = Qt.rgba(0, 0, 0, 0.35)
                ctx.stroke()
                ctx.beginPath()
                ctx.moveTo(2.5, 2)
                ctx.lineTo(10.5, 2)
                ctx.strokeStyle = Qt.rgba(1, 1, 1, 0.38)
                ctx.stroke()
            }
        }
        Rectangle { x: 0; y: ruler.height - 4; width: 1; height: 4; color: Style.playhead }
    }
    MouseArea {
        id: rulerMouse
        anchors.fill: parent
        hoverEnabled: true
        preventStealing: true
        cursorShape: pressed ? Qt.SizeHorCursor : Qt.PointingHandCursor
        function scrubTo(x) {
            const raw = Math.max(0, (x + ruler.offset) / ruler.ppf)
            ruler.exactScrubFrame = raw
            ruler.scrub(ruler.ppf >= 4 ? Math.floor(raw) : Math.round(raw))
        }
        // Shift while dragging the playhead snaps it to edits and markers.
        acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
        onEntered: ruler.hoverX = mouseX
        onExited: ruler.hoverX = -1
        onPressed: (event) => {
            Ui.activePanel = "timeline"
            Ui.activeMonitor = "program"
            if (event.button === Qt.MiddleButton) {
                scrubTo(event.x)
                ruler.revealPlayheadRequested()
                return
            }
            // Right-click: Premiere's ruler menu (marks, markers); over a
            // range marker's bar, that marker's Edit and Clear too. A
            // right-click on a picked range keeps the picks, so the menu's
            // Marker Color and Clear reach them all.
            if (event.button === Qt.RightButton) {
                const at = (event.x + ruler.offset) / ruler.ppf
                const range = ruler.markers.find(m => m.duration > 0 && at >= m.frame && at <= m.frame + m.duration)
                ruler.menuMarker = range ? range.frame : -1
                if (!range || Ui.pickedMarkers.indexOf(range.frame) < 0)
                    Ui.pickedMarkers = []
                rulerMenu.popup()
                return
            }
            Ui.pickedMarkers = []
            ruler.scrubShift = (event.modifiers & Qt.ShiftModifier) !== 0
            ruler.hoverX = event.x
            scrubTo(event.x)
        }
        onDoubleClicked: (event) => {
            if (event.button === Qt.LeftButton) {
                scrubTo(event.x)
                ruler.revealPlayheadRequested()
            }
        }
        onPositionChanged: (event) => {
            ruler.hoverX = event.x
            if (pressed && (pressedButtons & Qt.LeftButton)) {
                ruler.scrubShift = (event.modifiers & Qt.ShiftModifier) !== 0
                scrubTo(event.x)
            }
        }
    }
    // One menu for the ruler and every marker on it: `menuMarker` is the
    // marker right-clicked, -1 for the bare ruler.
    property real menuMarker: -1
    // The markers a marker command works on: the picked ones, else the one
    // right-clicked.
    function pickedOrMenu() {
        const picked = Ui.pickedMarkers.filter(f => timeline.markers.some(m => m.frame === f))
        return picked.length > 0 && picked.indexOf(menuMarker) >= 0 ? picked : menuMarker >= 0 ? [menuMarker] : picked
    }
    function colorPicked(color) {
        timeline.beginGesture()
        for (const f of pickedOrMenu()) {
            const m = timeline.markers.find(x => x.frame === f)
            if (m)
                timeline.editMarker(m.frame, m.frame, m.duration, m.name, m.comment, color)
        }
        timeline.endGesture()
    }
    function clearPicked() {
        timeline.beginGesture()
        for (const f of pickedOrMenu())
            timeline.removeMarker(f)
        timeline.endGesture()
        Ui.pickedMarkers = []
    }
    PMenu {
        id: rulerMenu
        objectName: "rulerMenu"
        PMenuItem { visible: ruler.menuMarker >= 0; height: visible ? implicitHeight : 0; text: qsTr("Edit Marker…"); onTriggered: Ui.editMarker(ruler.menuMarker) }
        PMenuItem { visible: ruler.menuMarker >= 0; height: visible ? implicitHeight : 0; text: qsTr("Go to Marker"); onTriggered: ruler.scrub(ruler.menuMarker) }
        PMenuItem {
            visible: ruler.menuMarker >= 0; height: visible ? implicitHeight : 0
            text: Ui.pickedMarkers.length > 1 ? qsTr("Clear Selected Markers") : qsTr("Clear Selected Marker")
            onTriggered: ruler.clearPicked()
        }
        // Marker Color: every picked marker (or the one right-clicked), one undo step.
        PMenu {
            id: markerColorMenu
            objectName: "markerColorMenu"
            title: qsTr("Marker Color")
            enabled: ruler.menuMarker >= 0
            Repeater {
                model: [qsTr("Green"), qsTr("Red"), qsTr("Purple"), qsTr("Orange"), qsTr("Yellow"), qsTr("White"), qsTr("Blue"), qsTr("Cyan")]
                PMenuItem {
                    required property int index
                    required property string modelData
                    text: modelData
                    iconName: "dot"
                    checkable: true
                    checked: { const m = timeline.markers.find(x => x.frame === ruler.menuMarker); return !!m && (m.color || 0) === index }
                    onTriggered: ruler.colorPicked(index)
                    Rectangle { x: 26; anchors.verticalCenter: parent.verticalCenter; width: 10; height: 10; radius: 0; color: Style.markerColor(index) }
                }
            }
        }
        PMenuSeparator { visible: ruler.menuMarker >= 0; height: visible ? implicitHeight : 0 }
        PMenuItem { command: "markers.in" }
        PMenuItem { command: "markers.out" }
        PMenuItem { command: "markers.clip" }
        PMenuItem { command: "markers.selection" }
        PMenuSeparator {}
        PMenuItem { command: "markers.goIn" }
        PMenuItem { command: "markers.goOut" }
        PMenuSeparator {}
        PMenuItem { command: "markers.clearIn" }
        PMenuItem { command: "markers.clearOut" }
        PMenuItem { command: "markers.clearInOut" }
        PMenuSeparator {}
        PMenuItem { command: "markers.add" }
        // A range marker over the marked In to Out, as Premiere offers.
        PMenuItem {
            objectName: "addRangeMarker"
            text: qsTr("Add Range Marker from In to Out")
            enabled: ruler.inPoint >= 0 && ruler.outPoint > ruler.inPoint
            onTriggered: {
                timeline.beginGesture()
                if (timeline.addMarker(ruler.inPoint)) {
                    const m = timeline.markers.find(x => x.frame === ruler.inPoint)
                    if (m)
                        timeline.editMarker(m.frame, m.frame, ruler.outPoint - ruler.inPoint, m.name, m.comment, m.color)
                }
                timeline.endGesture()
            }
        }
        PMenuItem { command: "markers.next" }
        PMenuItem { command: "markers.previous" }
        PMenuItem { command: "markers.clearAll" }
        PMenuSeparator {}
        PMenuItem { command: "markers.ripple"; checkable: true; checked: !!prefs.markersRipple }
        PMenuItem { command: "markers.copyPaste"; checkable: true; checked: typeof ops !== "undefined" && ops.markerOptions().copyPaste === true }
    }
    // The In/Out range's handles: drag an end to move In or Out, the grip in
    // its middle to move the whole range. Everywhere else the press goes on
    // to the ruler and moves the playhead (the whole lower half of the
    // range took it before, so the playhead couldn't be dragged there).
    MouseArea {
        id: rangeMouse
        objectName: "inOutBar"
        visible: ruler.inPoint >= 0 || ruler.outPoint >= 0
        readonly property real barLeft: Math.max(0, ruler.inPoint) * ruler.ppf - ruler.offset
        readonly property real barRight: (ruler.outPoint >= 0 ? ruler.outPoint : ruler.duration) * ruler.ppf - ruler.offset
        x: barLeft - 4
        width: Math.max(8, barRight - barLeft + 8)
        anchors.bottom: parent.bottom
        height: 13
        z: 1
        hoverEnabled: true
        preventStealing: true
        property string mode: ""
        property real pressX: 0
        property real startIn: 0
        property real startOut: 0
        property bool moved: false
        readonly property real endZone: Math.min(10, width / 3)
        // A range too narrow for a grip moves from its middle third.
        readonly property bool hasGrip: width >= 56
        function modeAt(x) {
            if (x < endZone)
                return "in"
            if (x > width - endZone)
                return "out"
            return Math.abs(x - width / 2) <= (hasGrip ? 9 : width / 6) ? "move" : ""
        }
        readonly property string activeMode: pressed ? mode : containsMouse ? modeAt(mouseX) : ""
        cursorShape: {
            const m = activeMode
            return m === "move" ? (pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor) : m === "" ? Qt.ArrowCursor : Qt.SizeHorCursor
        }
        onPressed: (event) => {
            mode = modeAt(event.x)
            if (mode === "") {
                // Not a handle: the ruler's, to scrub.
                event.accepted = false
                return
            }
            Ui.activePanel = "timeline"
            pressX = mapToItem(ruler, event.x, 0).x
            startIn = Math.max(0, ruler.inPoint)
            startOut = ruler.outPoint >= 0 ? ruler.outPoint : ruler.duration
            moved = false
        }
        onPositionChanged: (event) => {
            if (!pressed)
                return
            const d = Math.round((mapToItem(ruler, event.x, 0).x - pressX) / ruler.ppf)
            if (d !== 0)
                moved = true
            if (!moved)
                return
            if (mode === "in") {
                ruler.dragIn = Math.max(0, Math.min(startOut - 1, startIn + d))
                ruler.dragOut = startOut
            } else if (mode === "out") {
                ruler.dragIn = startIn
                ruler.dragOut = Math.max(startIn + 1, startOut + d)
            } else {
                const by = Math.max(-startIn, d)
                ruler.dragIn = startIn + by
                ruler.dragOut = startOut + by
            }
        }
        onReleased: (event) => {
            if (moved && ruler.dragIn >= 0)
                ruler.rangeMoved(ruler.dragIn, ruler.dragOut)
            else
                ruler.scrub(Math.max(0, Math.round((mapToItem(ruler, event.x, 0).x + ruler.offset) / ruler.ppf)))
            ruler.dragIn = ruler.dragOut = -1
            moved = false
        }
        // A drag that loses its grab leaves no phantom range to commit later.
        onCanceled: { ruler.dragIn = ruler.dragOut = -1; moved = false }
    }
    // Markers: a colored tag per marker, a band for its duration and its
    // name beside it when there's room. Click jumps to it, drag moves it,
    // double-click opens the Marker dialog, right-click offers the rest.
    // Keyed on the marker's id: adding or moving one marker builds or
    // updates that tag only, not every tag with its menu, and a moved
    // marker keeps its tag.
    KeyedListModel { id: markerModel; keyProperty: "id"; values: ruler.markers }
    // Tags show inside these bounds (pixels from the sequence start): they
    // move in 256 px steps with a screen of margin, so a scroll re-checks
    // the tags only when it crosses a step, and the tags away from the view
    // don't place themselves or their names on every pixel.
    readonly property real cullLeft: Math.floor(offset / 256) * 256 - 512
    readonly property real cullRight: cullLeft + Math.ceil(width / 256) * 256 + 1024
    // Which markers those bounds take in: one pass over the list per step,
    // where every tag worked it out for itself (twice, for the zoom and for
    // the bounds). A marker counts to its end or the next marker, whichever
    // is further: its name runs that far.
    readonly property var markerSpans: Array.from(markers || []).map((m, i, all) => [m.frame, Math.max(i + 1 < all.length ? all[i + 1].frame : Infinity, m.frame + m.duration)])
    readonly property int firstNear: {
        const from = (cullLeft - 12) / ppf
        let i = 0
        while (i < markerSpans.length && markerSpans[i][1] < from)
            ++i
        return i
    }
    readonly property int lastNear: {
        const to = cullRight / ppf
        let i = markerSpans.length - 1
        while (i >= 0 && markerSpans[i][0] > to)
            --i
        return i
    }
    Repeater {
        model: markerModel
        Item {
            id: tag
            objectName: "markerTag"
            required property var modelData
            required property int index
            readonly property var next: ruler.markers[index + 1]
            property real dragFrames: 0
            // Alt-drag: the marker's new duration while dragging (-1: none).
            property real dragDuration: -1
            readonly property real shownDuration: dragDuration >= 0 ? dragDuration : modelData.duration
            readonly property real frame: modelData.frame + dragFrames
            readonly property color tint: Style.markerColor(modelData.color)
            // Its tag, span and name (which runs to the next marker) reach the cull bounds.
            readonly property bool near: dragFrames !== 0 || dragDuration >= 0 || (index >= ruler.firstNear && index <= ruler.lastNear)
            visible: near
            z: 2
            x: near ? Math.round(frame * ruler.ppf - ruler.offset) : 0
            y: ruler.height - 15
            height: 12
            Rectangle {
                visible: tag.shownDuration > 0
                x: 0
                y: 2
                width: Math.max(2, tag.shownDuration * ruler.ppf)
                height: 6
                color: Qt.alpha(tag.tint, 0.45)
            }
            readonly property bool picked: Ui.pickedMarkers.indexOf(tag.modelData.frame) >= 0
            // Picked: a white rim around the tag.
            Rectangle { visible: tag.picked; x: -6; y: -1.5; width: 12; height: 9.5; radius: 0; color: Style.strong }
            Rectangle { visible: tag.picked; x: -4.6; y: 2.6; width: 9.2; height: 9.2; rotation: 45; color: Style.strong }
            Rectangle { x: -4.5; width: 9; height: 7; color: tag.tint }
            Rectangle { x: -3.2; y: 3.6; width: 6.4; height: 6.4; rotation: 45; color: tag.tint }
            Text {
                readonly property real room: !tag.near ? 0 : (tag.next ? tag.next.frame * ruler.ppf - ruler.offset : ruler.width) - tag.x - 10
                visible: tag.modelData.name.length > 0 && room > 24
                x: 7
                y: -1
                // Laid out again only while the name doesn't fit.
                width: Math.min(room, implicitWidth)
                elide: Text.ElideRight
                text: tag.modelData.name
                color: Style.text
                style: Text.Outline
                styleColor: "black"
                font.pixelSize: Math.max(8, Style.small - 2)
                renderType: Text.NativeRendering
            }
            MouseArea {
                id: grip
                x: -6
                width: 12
                height: 12
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                preventStealing: true
                cursorShape: pressed ? Qt.SizeHorCursor : Qt.PointingHandCursor
                property real pressX
                property bool moved: false
                property bool lengthen: false
                onPressed: (event) => {
                    pressX = mapToItem(ruler, event.x, 0).x
                    moved = false
                    // Alt-drag gives the marker a duration, as in Premiere.
                    lengthen = (event.modifiers & Qt.AltModifier) !== 0
                    Ui.activePanel = "timeline"
                    const f = tag.modelData.frame
                    if (event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier))
                        Ui.pickedMarkers = tag.picked ? Ui.pickedMarkers.filter(x => x !== f) : Ui.pickedMarkers.concat([f])
                    else if (!tag.picked)
                        Ui.pickedMarkers = [f]
                    if (event.button === Qt.RightButton) {
                        ruler.menuMarker = f
                        rulerMenu.popup()
                    }
                }
                onPositionChanged: (event) => {
                    if (!pressed || pressedButtons !== Qt.LeftButton)
                        return
                    const dx = mapToItem(ruler, event.x, 0).x - pressX
                    if (!moved && Math.abs(dx) < 3)
                        return
                    moved = true
                    if (lengthen) {
                        tag.dragDuration = Math.max(0, Math.round(dx / ruler.ppf))
                        return
                    }
                    let to = Math.max(0, Math.round(tag.modelData.frame + dx / ruler.ppf))
                    if (Ui.snapping)
                        to = timeline.snap(to, Math.max(1, Math.round(6 / ruler.ppf)), [], -1)
                    tag.dragFrames = to - tag.modelData.frame
                }
                onReleased: (event) => {
                    if (event.button !== Qt.LeftButton)
                        return
                    const m = tag.modelData
                    if (moved && lengthen && tag.dragDuration >= 0)
                        timeline.editMarker(m.frame, m.frame, tag.dragDuration, m.name, m.comment, m.color)
                    else if (moved && tag.dragFrames !== 0) {
                        const to = m.frame + tag.dragFrames
                        if (timeline.editMarker(m.frame, to, m.duration, m.name, m.comment, m.color))
                            Ui.pickedMarkers = Ui.pickedMarkers.map(x => x === m.frame ? to : x)
                    }
                    else if (!moved)
                        ruler.scrub(m.frame)
                    tag.dragFrames = 0
                    tag.dragDuration = -1
                }
                onCanceled: { tag.dragFrames = 0; tag.dragDuration = -1; moved = false }
                onDoubleClicked: Ui.editMarker(tag.modelData.frame)
                Loader {
                    active: grip.containsMouse
                    sourceComponent: PTip {
                    visible: grip.containsMouse && !grip.pressed
                    text: (tag.modelData.name || qsTr("Marker")) + "  " + (timeline.displayFormat, timeline.timecode(tag.modelData.frame))
                          + (tag.modelData.comment ? "\n" + tag.modelData.comment : "")
                    }
                }
            }
        }
    }
    ReviewNoteMarks {
        anchors.fill: parent
        notes: ruler.notes
        xOf: (frame) => frame * ruler.ppf - ruler.offset
    }
    // #80: clickable off-screen playhead pill at left/right ruler edge.
    readonly property real playheadViewX: ruler.position * ruler.ppf - ruler.offset
    readonly property bool playheadOffLeft: playheadViewX < -2
    readonly property bool playheadOffRight: playheadViewX > ruler.width + 2
    Rectangle {
        objectName: "offscreenPlayheadPill"
        visible: ruler.playheadOffLeft || ruler.playheadOffRight
        anchors.verticalCenter: parent.verticalCenter
        x: ruler.playheadOffLeft ? 4 : ruler.width - width - 4
        width: 24
        height: 16
        radius: 0
        z: 30
        color: offPillMouse.containsMouse ? Style.accent : Qt.alpha(Style.accent, 0.82)
        Behavior on color { ColorAnimation { duration: Style.motion(90) } }
        Text {
            anchors.centerIn: parent
            text: ruler.playheadOffLeft ? "◀" : "▶"
            color: Style.accentText
            font.pixelSize: 9
        }
        MouseArea {
            id: offPillMouse
            anchors.fill: parent
            // Extend the target to the viewport edge without enlarging the pill.
            anchors.leftMargin: ruler.playheadOffLeft ? -4 : 0
            anchors.rightMargin: ruler.playheadOffRight ? -4 : 0
            anchors.topMargin: -Math.min(4, Math.max(0, (ruler.height - parent.height) / 2))
            anchors.bottomMargin: anchors.topMargin
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: ruler.revealPlayheadRequested()
        }
        PTip {
            visible: offPillMouse.containsMouse
            text: qsTr("Jump to Playhead (%1)").arg(timeline.timecode(ruler.position))
        }
    }
}
