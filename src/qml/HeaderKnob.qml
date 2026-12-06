import QtQuick

// A small knob for the expanded audio track header: drag up or down (or
// wheel) to turn, double-click for the neutral value. The value shows
// beside it.
Item {
    id: knob
    property string label
    property real from: 0
    property real to: 1
    property real neutral: 0
    property real value: 0
    property string text
    signal edited(real value)
    implicitWidth: 18 + valueText.implicitWidth + 4
    implicitHeight: 18
    readonly property real fraction: (value - from) / Math.max(1e-6, to - from)
    // A dial to screen readers and the keyboard: arrows step a hundredth
    // of the range (Shift a thousandth), Home goes to the neutral value.
    activeFocusOnTab: true
    Accessible.role: Accessible.Dial
    Accessible.name: label
    Accessible.description: text
    function stepBy(n) { edited(Math.max(from, Math.min(to, value + n * (to - from) / 100))) }
    Keys.onUpPressed: (e) => stepBy((e.modifiers & Qt.ShiftModifier) ? 0.1 : 1)
    Keys.onRightPressed: (e) => stepBy((e.modifiers & Qt.ShiftModifier) ? 0.1 : 1)
    Keys.onDownPressed: (e) => stepBy((e.modifiers & Qt.ShiftModifier) ? -0.1 : -1)
    Keys.onLeftPressed: (e) => stepBy((e.modifiers & Qt.ShiftModifier) ? -0.1 : -1)
    Keys.onPressed: (e) => { if (e.key === Qt.Key_Home) { edited(neutral); e.accepted = true } }

    Rectangle {
        id: dial
        width: 16
        height: 16
        radius: 8
        anchors.verticalCenter: parent.verticalCenter
        color: Style.gray(0.169)
        border.color: mouse.containsMouse || mouse.pressed || knob.activeFocus ? Style.accent : Style.edge(0.333)
        Rectangle {
            width: 2
            height: 6
            radius: 1
            color: Style.strong
            x: dial.width / 2 - 1
            y: 1
            transformOrigin: Item.Bottom
            transform: Rotation { origin.x: 1; origin.y: 7; angle: -135 + 270 * knob.fraction }
        }
        MouseArea {
            id: mouse
            anchors.fill: parent
            hoverEnabled: true
            preventStealing: true
            property real startY
            property real startValue
            property bool fine: false
            onPressed: (e) => { startY = e.y; startValue = knob.value; fine = (e.modifiers & Qt.ShiftModifier) !== 0 }
            onPositionChanged: (e) => {
                if (!pressed)
                    return
                // Shift: a tenth of the travel for fine changes, re-anchored
                // where it was pressed or released, so the value never jumps.
                const nowFine = (e.modifiers & Qt.ShiftModifier) !== 0
                if (nowFine !== fine) {
                    startY = e.y
                    startValue = knob.value
                    fine = nowFine
                }
                const span = (knob.to - knob.from) / (fine ? 1500 : 150)
                knob.edited(Math.max(knob.from, Math.min(knob.to, startValue + (startY - e.y) * span)))
            }
            onDoubleClicked: knob.edited(knob.neutral)
            // A sixtieth of the range per wheel notch, scaled by how far it
            // went; a sideways swipe goes on to the track list behind.
            property real wheelRest: 0
            onWheel: (w) => {
                if (w.angleDelta.y === 0 || Math.abs(w.angleDelta.x) > Math.abs(w.angleDelta.y)) {
                    w.accepted = false
                    return
                }
                wheelRest += w.angleDelta.y
                const steps = wheelRest > 0 ? Math.floor(wheelRest / 120) : Math.ceil(wheelRest / 120)
                if (steps === 0)
                    return
                wheelRest -= steps * 120
                knob.edited(Math.max(knob.from, Math.min(knob.to, knob.value + steps * (knob.to - knob.from) / 60)))
            }
        }
        PTip { visible: mouse.containsMouse; text: knob.label + ": " + knob.text }
    }
    Text {
        id: valueText
        x: 20
        anchors.verticalCenter: parent.verticalCenter
        text: knob.text
        color: Style.textDim
        font.pixelSize: 9
        font.features: { "tnum": 1 }
    }
}
