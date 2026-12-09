import QtQuick

// The Object Mask tool on the Program Monitor's picture. The object under
// the pointer shows in red; a click (or a box dragged round it) masks it
// (the clip's Opacity mask), and the Track buttons follow it through the
// clip, its outline keyed on every frame. The Add and Subtract brushes (or Shift
// and Alt held) paint more of the object in or take some away, each
// stroke one undo step. Esc clears the selection, then puts the tool
// down; so does a right-click. The selecting is objectPicker's
// (objectpicker.h): MobileSAM when installed, else the color graph cut.
MouseArea {
    id: tool
    objectName: "objectMaskTool"
    acceptedButtons: Qt.LeftButton | Qt.RightButton
    hoverEnabled: true
    // "select", "add" or "subtract"; Shift and Alt switch while held.
    property string mode: "select"
    property bool shiftHeld: false
    property bool altHeld: false
    readonly property string effective: altHeld ? "subtract" : shiftHeld ? "add" : mode
    readonly property bool brushing: effective !== "select"
    // Brush radius, a percentage of the frame's height.
    readonly property real size: prefs.objectMaskBrushSize || 2.5
    readonly property color ink: effective === "subtract" ? Style.danger : Style.ok
    property var points: []
    // Select mode: where the press was; a drag past a few pixels draws a
    // box round the object instead of clicking on it.
    property point pressAt: Qt.point(-1, -1)
    property bool boxing: false
    // Re-read when the models change (a download starting or ending).
    readonly property bool downloading: { aiModels.models; return aiModels.isDownloading("sam") }
    cursorShape: brushing ? Qt.BlankCursor : Qt.CrossCursor

    function fraction(x, y) { return { x: x / width, y: y / height } }
    function modifiers(event) {
        shiftHeld = (event.modifiers & Qt.ShiftModifier) !== 0
        altHeld = (event.modifiers & Qt.AltModifier) !== 0
    }
    function prepare() {
        if (!program.playing)
            objectPicker.prepare(0, program.position)
    }

    Component.onCompleted: {
        forceActiveFocus()
        prepare()
    }
    Component.onDestruction: objectPicker.reset()
    // The frame under the playhead once it settles (not on every scrub
    // step: each prepare renders the frame and works out its embedding).
    Timer { id: settle; interval: 150; onTriggered: tool.prepare() }
    Connections {
        target: program
        function onPositionChanged() { settle.restart() }
        function onPlayingChanged() { settle.restart() }
    }
    Connections {
        target: timeline
        function onSelectionChanged() { settle.restart() }
    }
    Connections {
        target: aiModels
        function onInstalled(id) { if (id === "sam") settle.restart() }
    }
    Connections {
        target: objectPicker
        // The clip selected and its Opacity shown (for Mask Path tracking)
        // once the red selection has drawn: opening Effect Controls on a
        // newly selected clip takes a few frames.
        function onApplied(id, values) {
            if (timeline.selection.length === 1 && timeline.selection[0] === id)
                return
            Qt.callLater(() => {
                timeline.selectIds([id])
                Ui.showPanel("effectControls")
            })
        }
    }

    // Esc is the application's Deselect / Selection Tool shortcut: while
    // there is a selection, it clears that first.
    Keys.onShortcutOverride: (event) => event.accepted = event.key === Qt.Key_Escape && objectPicker.hasSelection
    Keys.onEscapePressed: {
        if (objectPicker.hasSelection)
            objectPicker.clear()
        else
            Ui.tool = "select"
    }
    Keys.onPressed: (event) => modifiers(event)
    Keys.onReleased: (event) => modifiers(event)

    onPressed: (event) => {
        if (event.button === Qt.RightButton) {
            Ui.tool = "select"
            return
        }
        forceActiveFocus()
        modifiers(event)
        if (!brushing) {
            pressAt = Qt.point(event.x, event.y)
            boxing = false
            return
        }
        points = [fraction(event.x, event.y)]
        canvas.painted = 0
        canvas.requestPaint()
    }
    onPositionChanged: (event) => {
        modifiers(event)
        ring.x = event.x - ring.width / 2
        ring.y = event.y - ring.height / 2
        if (!pressed) {
            if (!brushing) {
                const p = fraction(event.x, event.y)
                objectPicker.hover(p.x, p.y)
            } else {
                objectPicker.leave()
            }
            return
        }
        if (!brushing && pressAt.x >= 0) {
            if (!boxing && Math.hypot(event.x - pressAt.x, event.y - pressAt.y) > 6) {
                boxing = true
                objectPicker.leave()
            }
            if (boxing) {
                band.x = Math.min(pressAt.x, event.x)
                band.y = Math.min(pressAt.y, event.y)
                band.width = Math.abs(event.x - pressAt.x)
                band.height = Math.abs(event.y - pressAt.y)
            }
            return
        }
        if (points.length === 0)
            return
        const last = points[points.length - 1]
        // A point every few screen pixels is plenty.
        if (Math.hypot(event.x - last.x * width, event.y - last.y * height) < 4)
            return
        points.push(fraction(event.x, event.y))
        canvas.requestPaint()
    }
    onReleased: (event) => {
        if (event.button === Qt.LeftButton && pressAt.x >= 0) {
            const a = fraction(pressAt.x, pressAt.y), b = fraction(event.x, event.y)
            if (boxing)
                objectPicker.box(a.x, a.y, b.x, b.y)
            else
                objectPicker.click(a.x, a.y, "new")
            pressAt = Qt.point(-1, -1)
            boxing = false
            return
        }
        if (event.button !== Qt.LeftButton || points.length === 0)
            return
        const list = points
        points = []
        canvas.painted = 0
        canvas.requestPaint()
        objectPicker.stroke(list, effective !== "subtract", size / 100)
    }
    onCanceled: {
        pressAt = Qt.point(-1, -1)
        boxing = false
        points = []
        canvas.painted = 0
        canvas.requestPaint()
    }
    onExited: objectPicker.leave()

    // The selection, then what the pointer would pick, in red.
    Image {
        anchors.fill: parent
        visible: objectPicker.hasSelection
        source: objectPicker.hasSelection ? "image://objectmask/selection/" + objectPicker.selectionRevision : ""
        cache: false
        smooth: true
    }
    Image {
        anchors.fill: parent
        visible: objectPicker.hasHover && tool.containsMouse && !tool.brushing && !tool.pressed
        source: objectPicker.hasHover ? "image://objectmask/hover/" + objectPicker.hoverRevision : ""
        cache: false
        smooth: true
    }

    Rectangle { anchors.fill: parent; color: "transparent"; border.color: Style.accent; border.width: 1 }

    // The stroke being painted: only its new segments are drawn on each move.
    Canvas {
        id: canvas
        anchors.fill: parent
        opacity: 0.5
        property int painted: 0
        onPaint: {
            const ctx = getContext("2d")
            const p = tool.points
            if (p.length === 0 || painted === 0 || painted > p.length) {
                ctx.reset()
                painted = 0
            }
            if (p.length === 0)
                return
            ctx.strokeStyle = tool.ink
            ctx.fillStyle = tool.ink
            ctx.lineCap = "round"
            ctx.lineJoin = "round"
            const r = tool.size / 100 * height
            ctx.lineWidth = 2 * r
            if (painted === 0) {
                ctx.beginPath()
                ctx.arc(p[0].x * width, p[0].y * height, r, 0, 2 * Math.PI)
                ctx.fill()
                painted = 1
            }
            if (p.length > painted) {
                ctx.beginPath()
                ctx.moveTo(p[painted - 1].x * width, p[painted - 1].y * height)
                for (let i = painted; i < p.length; ++i)
                    ctx.lineTo(p[i].x * width, p[i].y * height)
                ctx.stroke()
                painted = p.length
            }
        }
    }

    // The box being dragged round an object.
    Rectangle {
        id: band
        objectName: "objectMaskBand"
        visible: tool.boxing
        color: Qt.alpha("#ff3030", 0.12)
        border.color: "#ff4646"
        border.width: 1.5
    }

    // The brush's outline under the pointer.
    Rectangle {
        id: ring
        visible: tool.brushing && tool.containsMouse
        width: 2 * tool.size / 100 * tool.height
        height: width
        radius: width / 2
        color: "transparent"
        border.color: tool.ink
        border.width: 1.5
        Icon { anchors.centerIn: parent; name: tool.effective === "subtract" ? "minus" : "plus"; size: 10; color: tool.ink }
    }

    // The tool's bar along the picture's top: Select, Add, Subtract, the
    // brush size, Clear, and how the selecting is done.
    Rectangle {
        id: bar
        objectName: "objectMaskBar"
        anchors.horizontalCenter: parent.horizontalCenter
        y: 8
        width: row.implicitWidth + 12
        height: 30
        radius: Style.radius + 2
        color: Qt.alpha(Style.menu, 0.94)
        border.color: Style.menuRim
        // The bar is the bar: no picking or hovering through it.
        MouseArea { anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.AllButtons; onEntered: objectPicker.leave() }
        Row {
            id: row
            x: 6
            anchors.verticalCenter: parent.verticalCenter
            spacing: 4
            IconButton {
                objectName: "objectMaskSelect"
                icon: "objectMask"
                iconSize: 15
                segment: true
                checked: tool.mode === "select"
                tip: qsTr("Select Object: hover to see it in red, click to mask it, or drag a box round it")
                onClicked: tool.mode = "select"
            }
            IconButton {
                objectName: "objectMaskAdd"
                icon: "plus"
                iconSize: 13
                segment: true
                tint: Style.ok
                checked: tool.mode === "add"
                enabled: objectPicker.hasSelection
                tip: qsTr("Add to Selection: paint over what is missing (or hold Shift)")
                onClicked: tool.mode = tool.mode === "add" ? "select" : "add"
            }
            IconButton {
                objectName: "objectMaskSubtract"
                icon: "minus"
                iconSize: 13
                segment: true
                tint: Style.danger
                checked: tool.mode === "subtract"
                enabled: objectPicker.hasSelection
                tip: qsTr("Subtract from Selection: paint over what doesn't belong (or hold Alt)")
                onClicked: tool.mode = tool.mode === "subtract" ? "select" : "subtract"
            }
            HotNumber {
                objectName: "objectMaskBrushSize"
                anchors.verticalCenter: parent.verticalCenter
                visible: tool.mode !== "select"
                value: tool.size
                from: 0.3
                to: 20
                step: 0.1
                decimals: 1
                suffix: " %"
                onEdited: (v) => prefs.set("objectMaskBrushSize", v)
            }
            IconButton {
                icon: "trash"
                iconSize: 12
                visible: objectPicker.hasSelection
                tip: qsTr("Clear the selection (Esc); the mask stays on the clip")
                onClicked: { objectPicker.clear(); tool.mode = "select" }
            }
            // AI tracking: the model finds the object again on each frame
            // and the mask takes its outline there (a shape key and a box
            // key per frame, one undo step), back, both ways, or forward
            // to the clip's edge.
            Row {
                spacing: 2
                anchors.verticalCenter: parent.verticalCenter
                visible: objectPicker.hasSelection && objectPicker.smart
                Repeater {
                    model: [
                        { dir: -1, icon: "playBack", name: "Backward", tip: qsTr("Track the object backward to the clip's start") },
                        { dir: 0, icon: "playAround", name: "Both", tip: qsTr("Track the object both ways, to the clip's start and end") },
                        { dir: 1, icon: "play", name: "Forward", tip: qsTr("Track the object forward to the clip's end") }
                    ]
                    IconButton {
                        required property var modelData
                        objectName: "objectMaskTrack" + modelData.name
                        icon: modelData.icon
                        iconSize: 12
                        enabled: !timeline.maskTracking
                        tip: modelData.tip
                        onClicked: timeline.trackMask(objectPicker.clip, program.position, modelData.dir, true, 16, -1, 1)
                    }
                }
                IconButton {
                    objectName: "objectMaskTrackStop"
                    visible: timeline.maskTracking
                    icon: "close"
                    iconSize: 10
                    tip: qsTr("Stop tracking")
                    onClicked: timeline.cancelMaskTracking()
                }
            }
            Rectangle { width: 1; height: 18; anchors.verticalCenter: parent.verticalCenter; color: Style.menuSeparator }
            Spinner {
                anchors.verticalCenter: parent.verticalCenter
                visible: objectPicker.busy || objectPicker.state === "preparing" || timeline.maskTracking
                size: 14
            }
            Text {
                objectName: "objectMaskStatus"
                anchors.verticalCenter: parent.verticalCenter
                color: Style.textDim
                font.pixelSize: Style.small
                text: timeline.maskTracking ? qsTr("Tracking %1%").arg(Math.round(timeline.maskTrackProgress * 100))
                    : objectPicker.state === "preparing" ? qsTr("Reading the frame…")
                    : objectPicker.state === "failed" ? (objectPicker.problem || qsTr("Can't select here"))
                    : objectPicker.problem !== "" && objectPicker.state === "" ? objectPicker.problem
                    : objectPicker.smart ? qsTr("AI selection")
                    : qsTr("Basic selection")
            }
            // Without the model: get it, here.
            PButton {
                objectName: "objectMaskGetModel"
                anchors.verticalCenter: parent.verticalCenter
                visible: !objectPicker.smart && objectPicker.state !== "preparing"
                compact: true
                implicitHeight: 20
                enabled: !tool.downloading
                text: tool.downloading ? qsTr("Downloading %1%").arg(Math.round((aiModels.progress.sam || 0) * 100))
                    : qsTr("Get AI Selection (%1)").arg(aiModels.sizeText("sam"))
                onClicked: aiModels.install("sam")
                PTip { visible: parent.hovered; text: qsTr("Download MobileSAM (and ONNX Runtime when needed) for object selection that knows what objects are") }
            }
        }
    }
}
