import QtQuick
import QtQuick.Layouts

// Dynamics' custom setup, laid out as Premiere's Clip Fx Editor: AutoGate,
// Compressor and Expander side by side, the Limiter under the Expander,
// each with its switch, its meter and its knobs. A section that is off
// dims; its knobs still turn, ready for when it is switched on.
Item {
    id: panel
    property var host // the TrackFxEditor

    // The effect's parameters by key; one lookup per change, not per knob.
    readonly property var params: {
        const map = {}
        const fx = host ? host.fx : null
        for (const p of (fx ? fx.params : []))
            map[p.key] = p
        return map
    }
    function on(key) { return !!params[key] && params[key].value >= 0.5 }
    // What each section is doing now: [compressor dB, expander dB, how shut
    // the gate is (0 to 1), limiter dB].
    readonly property var meter: host ? host.reduction : [0, 0, 0, 0]
    function begin() { if (host && host.clipId) timeline.beginGesture() }
    function end() { if (host && host.clipId) timeline.endGesture() }

    implicitHeight: 440

    component Knob: FxKnob {
        property string key
        param: panel.params[key] || ({})
        onEdited: (v) => panel.host.set(key, v)
        onDragStarted: panel.begin()
        onDragEnded: panel.end()
    }
    // A section's switch and name.
    component Head: Item {
        id: head
        property string key
        property string title
        width: parent ? parent.width : 0
        height: 30
        PCheckBox {
            objectName: "dynamicsSwitch_" + head.key
            anchors.centerIn: parent
            text: head.title
            source: () => panel.on(head.key)
            onToggled: panel.host.set(head.key, checked ? 1 : 0)
        }
    }
    // Gain reduction, as Premiere's: segments filling leftward from 0 dB
    // under a small scale, the one at 0 red while anything is turned down.
    component Reduction: Item {
        id: bar
        property real db: 0
        property bool live: true
        width: 132
        height: 34
        opacity: live ? 1 : 0.45
        readonly property int lit: live ? Math.min(24, Math.ceil(Math.max(0, db))) : 0
        Row {
            spacing: 1.5
            Repeater {
                model: 24
                Rectangle {
                    required property int index
                    // The rightmost is 0 dB; each one left of it a dB more.
                    readonly property int down: 23 - index
                    width: 4
                    height: 14
                    color: down === 0 ? (bar.lit > 0 ? "#e0564e" : Style.gray(0.05))
                                      : down < bar.lit ? Style.gray(0.86) : Style.gray(0.05)
                }
            }
        }
        Repeater {
            model: [{ at: 0, text: "dB" }, { at: 46, text: "-24" }, { at: 88, text: "-12" }, { at: 122, text: "0" }]
            Text {
                required property var modelData
                x: modelData.at
                y: 18
                text: modelData.text
                color: Style.textDim
                font.family: Style.font
                font.pixelSize: Style.small
            }
        }
    }
    component Led: Rectangle {
        property bool lit: false
        property color tint: "#e0564e"
        width: 30
        height: 14
        color: lit ? tint : Style.gray(0.05)
    }
    component Divider: Rectangle { width: 1; Layout.fillHeight: true; color: Style.gray(0.24) }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        // ---- AutoGate ----
        Column {
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignTop
            spacing: 6
            readonly property bool live: panel.on("gateOn")
            Head { key: "gateOn"; title: qsTr("AutoGate") }
            // Open, holding open, shut.
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 4
                height: 34
                opacity: parent.live ? 1 : 0.45
                Led { lit: parent.parent.live && (panel.meter[2] || 0) < 0.05; tint: "#57c46a" }
                Led { lit: parent.parent.live && (panel.meter[2] || 0) >= 0.05 && (panel.meter[2] || 0) < 0.9; tint: "#e8b13c" }
                Led { lit: parent.parent.live && (panel.meter[2] || 0) >= 0.9 }
            }
            Grid {
                anchors.horizontalCenter: parent.horizontalCenter
                columns: 2
                columnSpacing: 10
                rowSpacing: 8
                Knob { key: "gateThreshold"; label: qsTr("Threshold"); live: parent.parent.live }
                Knob { key: "gateAttack"; label: qsTr("Attack"); live: parent.parent.live }
                Knob { key: "gateRelease"; label: qsTr("Release"); live: parent.parent.live }
                Knob { key: "gateHold"; label: qsTr("Hold"); live: parent.parent.live }
                Knob { key: "gateRange"; label: qsTr("Range"); live: parent.parent.live }
            }
        }
        Divider {}
        // ---- Compressor ----
        Column {
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignTop
            spacing: 6
            readonly property bool live: panel.on("compOn")
            Head { key: "compOn"; title: qsTr("Compressor") }
            Reduction { objectName: "dynamicsCompMeter"; anchors.horizontalCenter: parent.horizontalCenter; db: panel.meter[0] || 0; live: parent.live }
            Grid {
                anchors.horizontalCenter: parent.horizontalCenter
                columns: 2
                columnSpacing: 10
                rowSpacing: 8
                Knob { key: "compThreshold"; label: qsTr("Threshold"); live: parent.parent.live }
                Knob { key: "compRatio"; label: qsTr("Ratio"); live: parent.parent.live }
                Knob { key: "compAttack"; label: qsTr("Attack"); live: parent.parent.live }
                Knob { key: "compRelease"; label: qsTr("Release"); live: parent.parent.live }
                // Auto works the make-up out from Threshold and Ratio, so the knob rests.
                Knob { key: "compMakeup"; label: qsTr("MakeUp"); live: parent.parent.live && !panel.on("compAuto") }
                Item {
                    width: 72
                    height: 92
                    PCheckBox {
                        anchors.centerIn: parent
                        text: qsTr("Auto")
                        opacity: parent.parent.parent.live ? 1 : 0.45
                        source: () => panel.on("compAuto")
                        onToggled: panel.host.set("compAuto", checked ? 1 : 0)
                    }
                }
            }
        }
        Divider {}
        // ---- Expander, and the Limiter under it ----
        Column {
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            Layout.alignment: Qt.AlignTop
            spacing: 6
            readonly property bool live: panel.on("expOn")
            readonly property bool limiting: panel.on("limOn")
            Head { key: "expOn"; title: qsTr("Expander") }
            Reduction { objectName: "dynamicsExpMeter"; anchors.horizontalCenter: parent.horizontalCenter; db: panel.meter[1] || 0; live: parent.live }
            Grid {
                anchors.horizontalCenter: parent.horizontalCenter
                columns: 2
                columnSpacing: 10
                rowSpacing: 8
                Knob { key: "expThreshold"; label: qsTr("Threshold"); live: parent.parent.live }
                Knob { key: "expRatio"; label: qsTr("Ratio"); live: parent.parent.live }
            }
            Rectangle { width: parent.width; height: 1; color: Style.gray(0.24) }
            Head { key: "limOn"; title: qsTr("Limiter") }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 8
                opacity: parent.limiting ? 1 : 0.45
                Led { objectName: "dynamicsLimitLed"; lit: parent.parent.limiting && (panel.meter[3] || 0) > 0.05 }
                Text { anchors.verticalCenter: parent.verticalCenter; text: qsTr("Limit"); color: Style.textDim; font.family: Style.font; font.pixelSize: Style.body }
            }
            Grid {
                anchors.horizontalCenter: parent.horizontalCenter
                columns: 2
                columnSpacing: 10
                rowSpacing: 8
                Knob { key: "limThreshold"; label: qsTr("Threshold"); live: parent.parent.limiting }
                Knob { key: "limRelease"; label: qsTr("Release"); live: parent.parent.limiting }
            }
            PCheckBox {
                objectName: "dynamicsSwitch_softClip"
                anchors.horizontalCenter: parent.horizontalCenter
                text: qsTr("SoftClip")
                source: () => panel.on("softClip")
                onToggled: panel.host.set("softClip", checked ? 1 : 0)
            }
        }
    }
}
