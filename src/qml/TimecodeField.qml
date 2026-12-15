import QtQuick
TextInput {
    id: field
    property var player
    property string shown
    property var parse: (input) => NaN
    signal done()
    text: shown; color: Style.accent
    font.features: { "tnum": 1 }
    selectByMouse: true
    onAccepted: {
        const frame = parse(text)
        if (frame >= 0 && player) player.seek(Math.round(frame))
        text = Qt.binding(() => field.shown)
        done()
    }
    onActiveFocusChanged: if (!activeFocus) text = Qt.binding(() => field.shown)
    Keys.onShortcutOverride: (event) => {
        if (event.key === Qt.Key_Escape || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) event.accepted = true
    }
    Keys.onEscapePressed: done()
    MouseArea {
        id: scrubArea; objectName: "timecodeScrub"; anchors.fill: parent; visible: !field.activeFocus; hoverEnabled: true; cursorShape: Qt.SizeHorCursor
        preventStealing: true
        property real pressX
        property real startFrame
        property bool dragged: false
        property bool relative: false
        property real frame
        function speedFor(modifiers) { return (modifiers & Qt.ShiftModifier) ? 10 : (modifiers & Qt.ControlModifier) ? 0.1 : 1 }
        function scrubTo(f) {
            frame = Math.max(0, Math.min(field.player.duration, f))
            field.player.scrub(Math.round(frame))
        }
        function stopRelative() {
            if (!relative) return
            relative = false
            pointerScrub.end()
        }
        onPressed: (event) => {
            pressX = event.x
            startFrame = field.player ? field.player.position : 0
            dragged = false
        }
        onPositionChanged: (event) => {
            if (!pressed || !field.player || relative) return
            const dx = event.x - pressX
            if (!dragged && Math.abs(dx) < 3) return
            if (!dragged) {
                field.player.pause()
                relative = typeof pointerScrub !== "undefined" && pointerScrub.begin(scrubArea, event.x, event.y)
            }
            dragged = true
            scrubTo(startFrame + dx * speedFor(event.modifiers))
        }
        Connections {
            target: scrubArea.relative ? pointerScrub : null
            function onMoved(dx, dy, modifiers) {
                if (field.player) scrubArea.scrubTo(scrubArea.frame + dx * scrubArea.speedFor(modifiers))
            }
        }
        onCanceled: stopRelative()
        Component.onDestruction: stopRelative()
        onReleased: (event) => {
            stopRelative()
            if (dragged) return
            if (event.modifiers & Qt.ControlModifier) {
                const now = timeline.displayFormat
                project.setSettings({ videoDisplayFormat: now === "frames" ? "timecode" : "frames" })
                return
            }
            field.forceActiveFocus()
            field.selectAll()
        }
    }
}
