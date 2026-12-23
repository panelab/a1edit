import QtQuick

// Premiere's blue scrubbable value: drag sideways to change it (Shift is ten
// times faster, Ctrl ten times finer), click to type a value.
Item {
    id: hot
    property real value
    property real from: -1e9
    property real to: 1e9
    property real step: 1
    property int decimals: 1
    property string suffix
    property bool editing: false
    // Several clips that differ (the Properties panel): a dash, not a number.
    property bool mixed: false
    // false: a drag only shows the value and commits once, on release
    // (Speed, where every step re-lays out clips).
    property bool live: true
    // A drag is one timeline gesture, so a scrub is one undo step (and
    // merges into one state copy) instead of one per pointer move.
    property bool gesture: true
    signal edited(real value)
    signal scrubStarted()
    signal scrubEnded()
    // A value shown and typed as something other than a number (a duration
    // as timecode): format(value) gives the text, parse(text) the value
    // (NaN leaves it as it was).
    property var format: null
    property var parse: null
    function textToValue(text) {
        if (text.trim() === "")
            return NaN
        return parse ? parse(text) : Number(text.replace(',', '.'))
    }
    // Its default, when it has one: a double-click puts the value back to it
    // (a single click still opens it for typing, a moment later so the
    // second click of a double can say otherwise).
    property real resetValue: NaN
    readonly property bool resettable: !isNaN(resetValue)
    // Most values are only displayed or scrubbed. Create the text editor
    // on the first click that actually enters typing mode.
    property PTextField field: null
    function startEditing() {
        if (!field)
            field = editor.createObject(hot)
        hot.editing = true
        field.text = hot.mixed ? "" : hot.format ? hot.format(hot.value) : hot.value.toFixed(hot.decimals)
        hot.placeField()
        field.forceActiveFocus()
        field.selectAll()
    }
    // The field is wider than most values: where it would run past the
    // panel's edge (a value in the last column of a narrow panel) it opens
    // leftwards instead of being cut off there.
    function placeField() {
        let edge = hot.parent
        while (edge && edge.parent && edge.clip !== true)
            edge = edge.parent
        if (!edge) {
            field.x = 0
            return
        }
        const at = hot.mapToItem(edge, 0, 0)
        const over = at.x + field.width - (edge.width - 4)
        field.x = over > 0 ? -Math.min(over, Math.max(0, at.x - 4)) : 0
    }
    Timer { id: editSoon; interval: 230; onTriggered: hot.startEditing() }
    property real dragValue: NaN
    readonly property real shownValue: isNaN(dragValue) ? value : dragValue
    // Escape during a drag: the value goes back to where it started and the
    // rest of the drag does nothing.
    function cancelScrub() {
        if (!mouse.scrubbing)
            return
        if (live)
            commit(mouse.startValue)
        dragValue = NaN
        mouse.cancelled = true
        endScrub()
    }
    function endScrub() {
        if (!mouse.scrubbing)
            return
        mouse.scrubbing = false
        if (mouse.relative) {
            mouse.relative = false
            pointerScrub.end()
        }
        if (Ui.scrubbing === hot)
            Ui.scrubbing = null
        if (!live && !isNaN(dragValue))
            commit(dragValue)
        dragValue = NaN
        if (gesture && typeof timeline !== "undefined" && timeline)
            timeline.endGesture()
        scrubEnded()
    }
    Component.onDestruction: endScrub()

    implicitWidth: Math.max(40, label.implicitWidth + 4)
    implicitHeight: 20

    function commit(v) {
        if (isNaN(v))
            return
        hot.edited(Math.min(hot.to, Math.max(hot.from, v)))
    }

    Text {
        id: label
        visible: !hot.editing
        anchors.verticalCenter: parent.verticalCenter
        text: hot.mixed && isNaN(hot.dragValue) ? "\u2014" : hot.format ? hot.format(hot.shownValue)
                                                      : hot.shownValue.toLocaleString(Qt.locale(), 'f', hot.decimals) + hot.suffix
        color: hot.enabled ? Style.accentInk : Style.textFaint
        font.family: Style.font
        font.pixelSize: Style.body
        font.underline: mouse.containsMouse
        font.features: { "tnum": 1 }
        renderType: Text.NativeRendering
    }
    MouseArea {
        id: mouse
        anchors.fill: parent
        visible: !hot.editing
        hoverEnabled: true
        cursorShape: Qt.SizeHorCursor
        preventStealing: true
        property real pressX
        property real startValue
        property bool dragged
        property bool scrubbing: false
        property bool cancelled: false
        // The pointer is locked (or wraps at the screen edge) and the drag
        // comes as deltas from pointerScrub, so it never runs out of
        // screen. scrubValue is where those deltas have taken the value.
        property bool relative: false
        property real scrubValue
        function speedFor(modifiers) {
            return (modifiers & Qt.ShiftModifier) ? 10 : (modifiers & Qt.ControlModifier) ? 0.1 : 1
        }
        function show(v) {
            if (hot.live)
                hot.commit(v)
            else
                hot.dragValue = v
        }
        onPressed: (event) => { pressX = event.x; startValue = hot.value; dragged = false; cancelled = false }
        onPositionChanged: (event) => {
            if (!pressed || cancelled || relative)
                return
            const dx = event.x - pressX
            if (!dragged && Math.abs(dx) < 2)
                return
            if (!dragged) {
                scrubbing = true
                Ui.scrubbing = hot
                if (hot.gesture && typeof timeline !== "undefined" && timeline)
                    timeline.beginGesture()
                hot.scrubStarted()
                relative = typeof pointerScrub !== "undefined" && pointerScrub.begin(mouse, event.x, event.y)
            }
            dragged = true
            const v = Math.min(hot.to, Math.max(hot.from, startValue + dx * hot.step * speedFor(event.modifiers)))
            scrubValue = v
            show(v)
        }
        Connections {
            target: mouse.relative ? pointerScrub : null
            function onMoved(dx, dy, modifiers) {
                if (mouse.cancelled)
                    return
                // Each delta at the speed of the moment, so Shift or Ctrl
                // pressed mid-drag changes the pace without a jump. Held
                // at a bound, so turning back moves it at once.
                mouse.scrubValue = Math.min(hot.to, Math.max(hot.from,
                                   mouse.scrubValue + dx * hot.step * mouse.speedFor(modifiers)))
                mouse.show(mouse.scrubValue)
            }
        }
        onCanceled: hot.endScrub()
        onReleased: {
            hot.endScrub()
            if (cancelled)
                return
            if (!dragged) {
                if (hot.resettable)
                    editSoon.restart()
                else
                    hot.startEditing()
            }
        }
        onDoubleClicked: {
            if (!hot.resettable)
                return
            editSoon.stop()
            if (hot.resetValue !== hot.value)
                hot.commit(hot.resetValue)
        }
    }
    Component {
        id: editor
        PTextField {
            visible: hot.editing
            anchors.verticalCenter: parent.verticalCenter
            width: 76
            height: 22
            onAccepted: { hot.commit(hot.textToValue(text)); hot.editing = false }
            // Up and Down step the value as it's typed (Shift ten steps), as in
            // Premiere; each step lands at once.
            function stepBy(n) {
                // A blank (mixed) field steps from the value, not from 0.
                const now = hot.textToValue(text)
                const v = Math.min(hot.to, Math.max(hot.from, (isNaN(now) ? hot.value : now) + n * hot.step))
                text = hot.format ? hot.format(v) : v.toFixed(hot.decimals)
                hot.commit(v)
                selectAll()
            }
            Keys.onUpPressed: (event) => stepBy((event.modifiers & Qt.ShiftModifier) ? 10 : 1)
            Keys.onDownPressed: (event) => stepBy((event.modifiers & Qt.ShiftModifier) ? -10 : -1)
            // Clicking away commits, as in Premiere; Escape cancels.
            onEscaped: hot.editing = false
            onActiveFocusChanged: {
                if (!activeFocus && hot.editing) {
                    hot.commit(hot.textToValue(text))
                    hot.editing = false
                }
            }
        }
    }
}
