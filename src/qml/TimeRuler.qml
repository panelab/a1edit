import QtQuick
import A1Edit
Item {
    id: ruler
    property bool scrubShift: false
    property real ppf: 4
    property real offset: 0
    property real fps: 30
    property real inPoint: -1
    property real outPoint: -1
    property var markers: []
    property var notes: []
    property real position: 0
    property real duration: 0
    property real dragIn: -1
    property real dragOut: -1
    readonly property real shownIn: dragIn >= 0 ? dragIn : inPoint
    readonly property real shownOut: dragOut >= 0 ? dragOut : outPoint
    signal scrub(real frame)
    signal rangeMoved(real inFrame, real outFrame)
    signal revealPlayheadRequested()
    clip: true
    Rectangle { anchors.fill: parent; color: Style.panelAlt }
    readonly property int nominal: Math.max(1, Math.round(fps))
    readonly property real major: {
        const units = [1, 2, 5, 10].filter(u => u < nominal)
        for (const s of [1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600]) units.push(s * nominal)
        for (const u of units)
            if (u * ppf >= 110) return u
        return units[units.length - 1]
    }
    readonly property int parts: major === 1 ? 1 : major === 2 ? 2 : (major % 5 === 0 ? 5 : 4)
    readonly property real minor: major / parts
    readonly property real firstTick: Math.floor(offset / ppf / major) * major
    readonly property int tickCount: Math.max(Math.ceil(width / 22) + 6, Math.ceil(width / (minor * ppf)) + parts + 1)
    Repeater {
        model: ruler.tickCount
        Rectangle {
            required property int index
            readonly property real frame: ruler.firstTick + index * ruler.minor
            readonly property bool isMajor: index % ruler.parts === 0
            visible: x <= ruler.width; x: Math.round(frame * ruler.ppf - ruler.offset); y: ruler.height - height - 3; width: 1; height: isMajor ? 10 : 4
            color: Style.textFaint
            Text {
                visible: parent.isMajor && parent.visible && prefs.timelineRulerNumbers !== false; x: 4; y: -12
                text: !visible ? "" : (timeline.displayFormat, timeline.audioDisplayFormat,
                                       timeline.audioUnits ? timeline.audioTimecode(parent.frame) : timeline.timecode(Math.round(parent.frame)))
                color: Style.textDim; font.pixelSize: Math.max(8, Style.small - 1)
                font.features: { "tnum": 1 }
            }
        }
    }
    Rectangle {
        id: rangeBand; visible: ruler.shownIn >= 0 || ruler.shownOut >= 0; x: Math.max(0, ruler.shownIn) * ruler.ppf - ruler.offset
        width: Math.max(2, (ruler.shownOut >= 0 ? ruler.shownOut : ruler.duration) * ruler.ppf - ruler.offset - x); height: parent.height
        color: Qt.alpha(Style.accent, ruler.dragIn >= 0 ? 0.30 : 0.18)
        Rectangle { width: 1; height: parent.height; color: Qt.alpha(Style.accent, 0.9) }
        Rectangle { x: parent.width - 1; width: 1; height: parent.height; color: Qt.alpha(Style.accent, 0.9) }
        Row {
            visible: rangeMouse.hasGrip; anchors.horizontalCenter: parent.horizontalCenter; y: parent.height - 12; spacing: 2
            Repeater {
                model: 3
                Rectangle {
                    width: 1.5; height: 7
                    color: rangeMouse.pressed && rangeMouse.mode === "move" || rangeMouse.hoverMode === "move" ? "white" : Qt.rgba(1, 1, 1, 0.6)
                }
            }
        }
    }
    readonly property var renderBar: previews.renderBar
    property var barPick: ({ from: 0, to: 0, state: "" })
    Repeater {
        model: ruler.renderBar.length
        Rectangle {
            id: segment
            required property int index
            readonly property var entry: ruler.renderBar[index] || ({ from: 0, to: 0, state: "" })
            x: entry.from * ruler.ppf - ruler.offset; anchors.bottom: parent.bottom; width: Math.max(1, (entry.to - entry.from) * ruler.ppf); height: 3
            color: entry.state === "rendered" ? Style.rendered : entry.state === "heavy" ? Style.renderHeavy : Style.renderRealtime; z: 4
            MouseArea {
                id: barMouse
                anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                height: 7; hoverEnabled: true; acceptedButtons: Qt.LeftButton | Qt.RightButton
                onPressed: (event) => {
                    if (event.button === Qt.RightButton) {
                        ruler.barPick = segment.entry
                        barMenu.popup()
                    } else { event.accepted = false }
                }
                onDoubleClicked: if (segment.entry.state !== "rendered") previews.render(segment.entry.from, segment.entry.to)
                Loader {
                    active: barMouse.containsMouse
                    sourceComponent: PTip {
                        visible: true; text: segment.entry.state === "rendered" ? qsTr("Rendered preview: plays from the render file")
                            : segment.entry.state === "heavy" ? qsTr("Needs rendering for smooth playback; double-click to render")
                            : qsTr("Plays in real time; double-click to render anyway")
                    }
                }
            }
        }
    }
    PMenu {
        id: barMenu
        PMenuItem { enabled: ruler.barPick.state !== "rendered" && !previews.busy; text: qsTr("Render This Section"); onTriggered: previews.render(ruler.barPick.from, ruler.barPick.to) }
        PMenuItem { enabled: ruler.barPick.state === "rendered"; text: qsTr("Delete Render Files Here"); onTriggered: previews.deleteRange(ruler.barPick.from, ruler.barPick.to) }
        PMenuSeparator {}
        PMenuItem { command: "sequence.renderInOut" }
        PMenuItem { command: "sequence.deleteRenderFiles" }
    }
    Rectangle {
        visible: previews.busy; x: -ruler.offset; anchors.bottom: parent.bottom; width: Math.max(0, ruler.duration * ruler.ppf) * previews.progress; height: 1
        color: Style.strong; opacity: 0.6
    }
    Item {
        z: 3; x: ruler.position * ruler.ppf - ruler.offset; height: parent.height
        Rectangle { x: -6; y: parent.height - 16; width: 12; height: 8; radius: 2; color: Style.accent }
        Rectangle { x: -4.2; y: parent.height - 12; width: 8.5; height: 8.5; rotation: 45; color: Style.accent }
        Rectangle { x: 0; width: 1; height: parent.height; color: Style.accent }
    }
    MouseArea {
        anchors.fill: parent; preventStealing: true
        function scrubTo(x) { ruler.scrub(Math.max(0, Math.round((x + ruler.offset) / ruler.ppf))) }
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onPressed: (event) => {
            Ui.activePanel = "timeline"
            Ui.activeMonitor = "program"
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
            scrubTo(event.x)
        }
        onPositionChanged: (event) => { if (pressed && (pressedButtons & Qt.LeftButton)) { ruler.scrubShift = (event.modifiers & Qt.ShiftModifier) !== 0; scrubTo(event.x) } }
    }
    property real menuMarker: -1
    function pickedOrMenu() {
        const picked = Ui.pickedMarkers.filter(f => timeline.markers.some(m => m.frame === f))
        return picked.length > 0 && picked.indexOf(menuMarker) >= 0 ? picked : menuMarker >= 0 ? [menuMarker] : picked
    }
    function colorPicked(color) {
        timeline.beginGesture()
        for (const f of pickedOrMenu()) {
            const m = timeline.markers.find(x => x.frame === f)
            if (m) timeline.editMarker(m.frame, m.frame, m.duration, m.name, m.comment, color)
        }
        timeline.endGesture()
    }
    function clearPicked() {
        timeline.beginGesture()
        for (const f of pickedOrMenu()) timeline.removeMarker(f)
        timeline.endGesture()
        Ui.pickedMarkers = []
    }
    PMenu {
        id: rulerMenu; objectName: "rulerMenu"
        PMenuItem { visible: ruler.menuMarker >= 0; height: visible ? implicitHeight : 0; text: qsTr("Edit Marker…"); onTriggered: Ui.editMarker(ruler.menuMarker) }
        PMenuItem { visible: ruler.menuMarker >= 0; height: visible ? implicitHeight : 0; text: qsTr("Go to Marker"); onTriggered: ruler.scrub(ruler.menuMarker) }
        PMenuItem {
            visible: ruler.menuMarker >= 0; height: visible ? implicitHeight : 0
            text: Ui.pickedMarkers.length > 1 ? qsTr("Clear Selected Markers") : qsTr("Clear Selected Marker")
            onTriggered: ruler.clearPicked()
        }
        PMenu {
            id: markerColorMenu; objectName: "markerColorMenu"; title: qsTr("Marker Color"); enabled: ruler.menuMarker >= 0
            Repeater {
                model: [qsTr("Green"), qsTr("Red"), qsTr("Purple"), qsTr("Orange"), qsTr("Yellow"), qsTr("White"), qsTr("Blue"), qsTr("Cyan")]
                PMenuItem {
                    required property int index
                    required property string modelData
                    text: modelData; iconName: "dot"; checkable: true
                    checked: { const m = timeline.markers.find(x => x.frame === ruler.menuMarker); return !!m && (m.color || 0) === index }
                    onTriggered: ruler.colorPicked(index)
                    Rectangle { x: 26; anchors.verticalCenter: parent.verticalCenter; width: 10; height: 10; radius: 2; color: Style.markerColor(index) }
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
        PMenuItem {
            objectName: "addRangeMarker"; text: qsTr("Add Range Marker from In to Out"); enabled: ruler.inPoint >= 0 && ruler.outPoint > ruler.inPoint
            onTriggered: {
                timeline.beginGesture()
                if (timeline.addMarker(ruler.inPoint)) {
                    const m = timeline.markers.find(x => x.frame === ruler.inPoint)
                    if (m) timeline.editMarker(m.frame, m.frame, ruler.outPoint - ruler.inPoint, m.name, m.comment, m.color)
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
    MouseArea {
        id: rangeMouse; objectName: "inOutBar"; visible: ruler.inPoint >= 0 || ruler.outPoint >= 0
        readonly property real barLeft: Math.max(0, ruler.inPoint) * ruler.ppf - ruler.offset
        readonly property real barRight: (ruler.outPoint >= 0 ? ruler.outPoint : ruler.duration) * ruler.ppf - ruler.offset
        x: barLeft - 4; width: Math.max(8, barRight - barLeft + 8); anchors.bottom: parent.bottom; height: 13; z: 1; hoverEnabled: true; preventStealing: true
        property string mode: ""
        property real pressX: 0
        property real startIn: 0
        property real startOut: 0
        property bool moved: false
        readonly property real endZone: Math.min(7, width / 3)
        readonly property bool hasGrip: width >= 56
        function modeAt(x) {
            if (x < endZone) return "in"
            if (x > width - endZone) return "out"
            return Math.abs(x - width / 2) <= (hasGrip ? 9 : width / 6) ? "move" : ""
        }
        readonly property string hoverMode: containsMouse && !pressed ? modeAt(mouseX) : ""
        cursorShape: {
            const m = pressed ? mode : modeAt(mouseX)
            return m === "move" ? (pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor) : m === "" ? Qt.ArrowCursor : Qt.SizeHorCursor
        }
        onPressed: (event) => {
            mode = modeAt(event.x)
            if (mode === "") {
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
            if (!pressed) return
            const d = Math.round((mapToItem(ruler, event.x, 0).x - pressX) / ruler.ppf)
            if (d !== 0) moved = true
            if (!moved) return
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
        onCanceled: { ruler.dragIn = ruler.dragOut = -1; moved = false }
    }
    KeyedListModel { id: markerModel; keyProperty: "id"; values: ruler.markers }
    readonly property real cullLeft: Math.floor(offset / 256) * 256 - 512
    readonly property real cullRight: cullLeft + Math.ceil(width / 256) * 256 + 1024
    Repeater {
        model: markerModel
        Item {
            id: tag; objectName: "markerTag"
            required property var modelData
            required property int index
            readonly property var next: ruler.markers[index + 1]
            property real dragFrames: 0
            property real dragDuration: -1
            readonly property real shownDuration: dragDuration >= 0 ? dragDuration : modelData.duration
            readonly property real frame: modelData.frame + dragFrames
            readonly property color tint: Style.markerColor(modelData.color)
            readonly property bool near: frame * ruler.ppf <= ruler.cullRight
                                         && Math.max(next ? next.frame : Infinity, frame + shownDuration) * ruler.ppf + 12 >= ruler.cullLeft
            visible: near; z: 2; x: near ? Math.round(frame * ruler.ppf - ruler.offset) : 0; y: ruler.height - 15; height: 12
            Rectangle { visible: tag.shownDuration > 0; x: 0; y: 2; width: Math.max(2, tag.shownDuration * ruler.ppf); height: 6; color: Qt.alpha(tag.tint, 0.45) }
            readonly property bool picked: Ui.pickedMarkers.indexOf(tag.modelData.frame) >= 0
            Rectangle { visible: tag.picked; x: -6; y: -1.5; width: 12; height: 9.5; radius: 1; color: Style.strong }
            Rectangle { visible: tag.picked; x: -4.6; y: 2.6; width: 9.2; height: 9.2; rotation: 45; color: Style.strong }
            Rectangle { x: -4.5; width: 9; height: 7; color: tag.tint }
            Rectangle { x: -3.2; y: 3.6; width: 6.4; height: 6.4; rotation: 45; color: tag.tint }
            Text {
                readonly property real room: !tag.near ? 0 : (tag.next ? tag.next.frame * ruler.ppf - ruler.offset : ruler.width) - tag.x - 10
                visible: tag.modelData.name.length > 0 && room > 24; x: 7; y: -1; width: room; elide: Text.ElideRight; text: tag.modelData.name; color: Style.text
                style: Text.Outline; styleColor: "black"; font.pixelSize: Math.max(8, Style.small - 2); renderType: Text.NativeRendering
            }
            MouseArea {
                id: grip; x: -6; width: 12; height: 12; hoverEnabled: true; acceptedButtons: Qt.LeftButton | Qt.RightButton; preventStealing: true
                cursorShape: pressed ? Qt.SizeHorCursor : Qt.PointingHandCursor
                property real pressX
                property bool moved: false
                property bool lengthen: false
                onPressed: (event) => {
                    pressX = mapToItem(ruler, event.x, 0).x
                    moved = false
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
                    if (!pressed || pressedButtons !== Qt.LeftButton) return
                    const dx = mapToItem(ruler, event.x, 0).x - pressX
                    if (!moved && Math.abs(dx) < 3) return
                    moved = true
                    if (lengthen) {
                        tag.dragDuration = Math.max(0, Math.round(dx / ruler.ppf))
                        return
                    }
                    let to = Math.max(0, Math.round(tag.modelData.frame + dx / ruler.ppf))
                    if (Ui.snapping) to = timeline.snap(to, Math.max(1, Math.round(6 / ruler.ppf)), [], -1)
                    tag.dragFrames = to - tag.modelData.frame
                }
                onReleased: (event) => {
                    if (event.button !== Qt.LeftButton) return
                    const m = tag.modelData
                    if (moved && lengthen && tag.dragDuration >= 0)
                        timeline.editMarker(m.frame, m.frame, tag.dragDuration, m.name, m.comment, m.color)
                    else if (moved && tag.dragFrames !== 0) {
                        const to = m.frame + tag.dragFrames
                        if (timeline.editMarker(m.frame, to, m.duration, m.name, m.comment, m.color))
                            Ui.pickedMarkers = Ui.pickedMarkers.map(x => x === m.frame ? to : x)
                    }
                    else if (!moved) ruler.scrub(m.frame)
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
        anchors.fill: parent; notes: ruler.notes
        xOf: (frame) => frame * ruler.ppf - ruler.offset
    }
    readonly property real playheadViewX: ruler.position * ruler.ppf - ruler.offset
    readonly property bool playheadOffLeft: playheadViewX < -2
    readonly property bool playheadOffRight: playheadViewX > ruler.width + 2
    Rectangle {
        objectName: "offscreenPlayheadPill"; visible: ruler.playheadOffLeft || ruler.playheadOffRight; anchors.verticalCenter: parent.verticalCenter
        x: ruler.playheadOffLeft ? 4 : ruler.width - width - 4; width: 24; height: 16; radius: 8; z: 30
        color: offPillMouse.containsMouse ? Style.accent : Qt.alpha(Style.accent, 0.82)
        Text { anchors.centerIn: parent; text: ruler.playheadOffLeft ? "◀" : "▶"; color: "white"; font.pixelSize: 9 }
        MouseArea { id: offPillMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: ruler.revealPlayheadRequested() }
        PTip { visible: offPillMouse.containsMouse; text: qsTr("Jump to Playhead (%1)").arg(timeline.timecode(ruler.position)) }
    }
}
