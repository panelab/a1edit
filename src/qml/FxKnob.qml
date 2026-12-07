import QtQuick

// An audio effect editor's knob, as Premiere's Clip Fx Editor draws them: a
// ring with a pointer, the value in blue under it (drag it sideways or
// click to type) and the name below. Drag the dial up or down to turn it
// (Shift for a tenth of the travel), wheel to step, double-click for the
// default. Times and other wide ranges turn on a logarithmic sweep, so the
// short end isn't crammed into the first few degrees.
Item {
    id: knob
    // The effect's parameter: {key, label, value, min, max, step, decimals,
    // suffix, defaultValue}.
    property var param: ({})
    property string label: param.label || ""
    property bool live: true // false dims it: its section is switched off
    signal edited(real value)
    signal dragStarted()
    signal dragEnded()

    readonly property real from: param.min !== undefined ? param.min : 0
    readonly property real to: param.max !== undefined ? param.max : 1
    readonly property real value: param.value !== undefined ? param.value : 0
    readonly property bool sweepLog: from > 0 && to / from >= 50
    readonly property real fraction: {
        const v = Math.max(from, Math.min(to, value))
        return sweepLog ? Math.log(v / from) / Math.log(to / from) : (v - from) / Math.max(1e-9, to - from)
    }
    function valueAt(f) {
        f = Math.max(0, Math.min(1, f))
        const v = sweepLog ? from * Math.pow(to / from, f) : from + (to - from) * f
        const step = param.step > 0 ? param.step : 0
        return Math.max(from, Math.min(to, step > 0 ? Math.round(v / step) * step : v))
    }
    function turnTo(f) {
        const v = valueAt(f)
        if (v !== value)
            edited(v)
    }

    implicitWidth: 72
    implicitHeight: 92
    opacity: live ? 1 : 0.45
    activeFocusOnTab: true
    Accessible.role: Accessible.Dial
    Accessible.name: label
    Keys.onUpPressed: (e) => turnTo(fraction + ((e.modifiers & Qt.ShiftModifier) ? 0.001 : 0.01))
    Keys.onRightPressed: (e) => turnTo(fraction + ((e.modifiers & Qt.ShiftModifier) ? 0.001 : 0.01))
    Keys.onDownPressed: (e) => turnTo(fraction - ((e.modifiers & Qt.ShiftModifier) ? 0.001 : 0.01))
    Keys.onLeftPressed: (e) => turnTo(fraction - ((e.modifiers & Qt.ShiftModifier) ? 0.001 : 0.01))

    Rectangle {
        id: dial
        objectName: "fxKnobDial"
        width: 40
        height: 40
        radius: 20
        anchors.horizontalCenter: parent.horizontalCenter
        y: 2
        color: "transparent"
        border.width: 2
        border.color: Style.gray(0.78)
        // The ring it is picked with: under the pointer, held, or focused.
        Rectangle {
            anchors.centerIn: parent
            width: 48
            height: 48
            radius: 24
            color: "transparent"
            border.width: 2.5
            border.color: Style.accent
            visible: turn.pressed || turn.containsMouse || knob.activeFocus
        }
        Item {
            anchors.fill: parent
            rotation: -135 + 270 * knob.fraction
            Rectangle { x: parent.width / 2 - 1; y: 4; width: 2; height: 15; radius: 1; color: Style.gray(0.86) }
        }
        MouseArea {
            id: turn
            anchors.fill: parent
            anchors.margins: -4
            hoverEnabled: true
            preventStealing: true
            property real startY
            property real startFraction
            property bool fine: false
            onPressed: (e) => {
                knob.forceActiveFocus()
                startY = e.y
                startFraction = knob.fraction
                fine = (e.modifiers & Qt.ShiftModifier) !== 0
                knob.dragStarted()
            }
            onPositionChanged: (e) => {
                if (!pressed)
                    return
                // Shift re-anchors where it went down or came up, so the
                // value never jumps.
                const nowFine = (e.modifiers & Qt.ShiftModifier) !== 0
                if (nowFine !== fine) {
                    startY = e.y
                    startFraction = knob.fraction
                    fine = nowFine
                }
                knob.turnTo(startFraction + (startY - e.y) / (fine ? 1500 : 150))
            }
            onReleased: knob.dragEnded()
            onCanceled: knob.dragEnded()
            onDoubleClicked: if (knob.param.defaultValue !== undefined) knob.edited(knob.param.defaultValue)
            property real wheelRest: 0
            onWheel: (w) => {
                if (w.angleDelta.y === 0) {
                    w.accepted = false
                    return
                }
                wheelRest += w.angleDelta.y
                const steps = wheelRest > 0 ? Math.floor(wheelRest / 120) : Math.ceil(wheelRest / 120)
                if (steps === 0)
                    return
                wheelRest -= steps * 120
                knob.turnTo(knob.fraction + steps / 60)
            }
        }
    }
    HotNumber {
        objectName: "fxKnobValue"
        anchors.horizontalCenter: parent.horizontalCenter
        y: 50
        value: knob.value
        resetValue: knob.param.defaultValue !== undefined ? knob.param.defaultValue : NaN
        from: knob.from
        to: knob.to
        step: knob.param.step > 0 ? knob.param.step : (knob.to - knob.from) / 200
        decimals: knob.param.decimals || 0
        suffix: knob.param.suffix || ""
        onEdited: (v) => knob.edited(v)
    }
    Text {
        anchors.horizontalCenter: parent.horizontalCenter
        y: 72
        width: parent.width
        horizontalAlignment: Text.AlignHCenter
        text: knob.label
        color: Style.textDim
        font.family: Style.font
        font.pixelSize: Style.body
        elide: Text.ElideRight
    }
}
