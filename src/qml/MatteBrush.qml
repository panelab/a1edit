import QtQuick

// Remove Background's brush on the Program Monitor: a click picks the
// subject, a drag paints it in; with the Exclude brush (or Alt held) the
// stroke marks backdrop instead. Strokes key on the current frame, so a
// stroke on a frame that went wrong fixes it and re-propagates from there.
// Right-click or Esc puts the tool down.
MouseArea {
    id: brush
    objectName: "matteBrush"
    acceptedButtons: Qt.LeftButton | Qt.RightButton
    hoverEnabled: true
    cursorShape: Qt.BlankCursor
    // Brush radius as a percentage of the frame's height.
    readonly property real size: prefs.matteBrushSize || 2
    readonly property bool excluding: Ui.tool === "matteExclude"
    property var points: []
    property bool altHeld: false
    readonly property color ink: (excluding !== altHeld) ? Style.danger : Style.ok

    function finish(include) {
        const list = points
        points = []
        canvas.painted = 0
        canvas.requestPaint()
        if (list.length === 0)
            return
        const id = matteTool.target(program.position)
        if (!id)
            return
        const index = matteTool.stroke(id, program.position, list, include, size / 100)
        if (index >= 0) {
            timeline.selectIds([id])
            Ui.showPanel("effectControls")
        }
    }

    onVisibleChanged: if (visible) forceActiveFocus()
    Keys.onEscapePressed: Ui.tool = "select"
    onPressed: (event) => {
        if (event.button === Qt.RightButton) {
            Ui.tool = "select"
            return
        }
        altHeld = (event.modifiers & Qt.AltModifier) !== 0
        points = [{ x: event.x / width, y: event.y / height }]
        canvas.painted = 0
        canvas.requestPaint()
    }
    onPositionChanged: (event) => {
        ring.x = event.x - ring.width / 2
        ring.y = event.y - ring.height / 2
        if (!pressed || points.length === 0)
            return
        const last = points[points.length - 1]
        // A point every few screen pixels is plenty for the cut.
        if (Math.hypot(event.x - last.x * width, event.y - last.y * height) < 4)
            return
        points.push({ x: event.x / width, y: event.y / height })
        canvas.requestPaint()
    }
    onReleased: (event) => {
        if (event.button === Qt.LeftButton)
            finish(excluding === altHeld)
    }
    // The grab taken away mid-stroke (a popup, the window deactivated): the
    // half stroke goes, nothing is painted into the matte.
    onCanceled: {
        points = []
        canvas.painted = 0
        canvas.requestPaint()
    }

    Rectangle { anchors.fill: parent; color: "transparent"; border.color: Style.accent; border.width: 1 }

    // Only the new segments are drawn on each move (the whole polyline over
    // a monitor-sized canvas was re-stroked every 4 px). Opaque ink in a
    // translucent canvas, so overlapping segments don't darken.
    Canvas {
        id: canvas
        anchors.fill: parent
        opacity: 0.55
        property int painted: 0 // points already on the canvas
        onPaint: {
            const ctx = getContext("2d")
            const p = brush.points
            if (p.length === 0 || painted === 0 || painted > p.length) {
                ctx.reset()
                painted = 0
            }
            if (p.length === 0)
                return
            ctx.strokeStyle = brush.ink
            ctx.fillStyle = brush.ink
            ctx.lineCap = "round"
            ctx.lineJoin = "round"
            const r = brush.size / 100 * height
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

    // The brush's outline under the pointer, its size on the picture.
    Rectangle {
        id: ring
        visible: brush.containsMouse
        width: 2 * brush.size / 100 * brush.height
        height: width
        radius: width / 2
        color: "transparent"
        border.color: brush.ink
        border.width: 1
        Rectangle { anchors.centerIn: parent; width: 3; height: 3; radius: 1.5; color: brush.ink }
    }
}
