import QtQuick
import QtQuick.Layouts

// The recording bar over a Voice sequence's timeline (Window > Voice
// Editor), as Audition's transport: record line by line onto the armed
// track (else the targeted one), the take drawing on the timeline as it
// records. While recording: Record again (Alt+R) keeps the line and goes
// straight on into the next; Return stops and keeps it; Backspace records
// the line again from its start; Escape stops and throws it away.
Rectangle {
    id: bar
    readonly property var recorder: Ui.voiceOverRecorder
    readonly property bool recording: voiceOver.recording
    readonly property int track: recorder ? recorder.lineTrack() : -1
    readonly property string trackName: { timeline.tracks; const t = timeline.tracks.find(x => x.index === track); return t ? t.name : "" }
    color: Style.header

    component BarButton: Rectangle {
        id: button
        property string icon
        property string label
        property string tip
        property color tint: Style.text
        property bool lit: false
        signal clicked()
        implicitWidth: row.implicitWidth + 16
        implicitHeight: 26
        radius: 4
        opacity: enabled ? 1 : 0.4
        color: lit ? Qt.alpha(tint, 0.22) : mouse.pressed ? Style.pressed : mouse.containsMouse ? Style.hover : Style.raised
        border.width: lit ? 1 : 0
        border.color: tint
        Row {
            id: row
            anchors.centerIn: parent
            spacing: 6
            Icon { name: button.icon; color: button.tint; size: 14; anchors.verticalCenter: parent.verticalCenter }
            Text { text: button.label; color: Style.text; font.pixelSize: 12; anchors.verticalCenter: parent.verticalCenter; visible: text !== "" }
        }
        MouseArea { id: mouse; anchors.fill: parent; hoverEnabled: true; onClicked: button.clicked() }
        PTip { visible: mouse.containsMouse && button.tip !== ""; text: button.tip }
    }

    RowLayout {
        anchors { fill: parent; leftMargin: 8; rightMargin: 8 }
        spacing: 6

        BarButton {
            objectName: "voiceRecord"
            icon: "record"
            label: bar.recording ? qsTr("Next Line") : qsTr("Record")
            tint: Style.danger
            lit: bar.recording
            tip: (bar.recording ? qsTr("Keep this line and record the next") : qsTr("Record at the playhead")) + "  " + Ui.keyText("voiceOver.recordLine")
            onClicked: Ui.run("voiceOver.recordLine")
        }
        BarButton {
            icon: "undo"; label: qsTr("Redo Line"); enabled: bar.recording
            tip: qsTr("Record this line again from its start  ⌫")
            onClicked: bar.recorder.redoLine()
        }
        BarButton {
            icon: "stop"; label: qsTr("Stop"); enabled: bar.recording || program.playing
            tip: qsTr("Stop and keep the line  ↩")
            onClicked: { if (bar.recording) bar.recorder.stop(); else program.pause() }
        }
        BarButton {
            icon: "close"; label: qsTr("Discard"); enabled: bar.recording
            tip: qsTr("Stop and throw the line away  ⎋")
            onClicked: bar.recorder.discardLine()
        }
        Rectangle { width: 1; Layout.fillHeight: true; Layout.margins: 6; color: Style.line }
        Text {
            text: timeline.timecode(program.position)
            color: bar.recording ? Style.danger : Style.text
            font.family: "Menlo"
            font.pixelSize: 15
        }
        Text {
            visible: bar.recording
            text: qsTr("● Line %1").arg(bar.recorder ? Math.max(1, bar.recorder.lines + 1) : 1)
            color: Style.danger
            font.pixelSize: 12
            font.bold: true
        }
        Text {
            visible: !bar.recording
            Layout.fillWidth: true
            elide: Text.ElideRight
            text: bar.track >= 0
                  ? qsTr("Records on %1 · %2 record / next line · ↩ stop · ⌫ redo line · ⎋ discard").arg(bar.trackName).arg(Ui.keyText("voiceOver.recordLine"))
                  : qsTr("Arm a track (R on its header) to record")
            color: Style.textDim
            font.pixelSize: 11
        }
        Item { Layout.fillWidth: true; visible: bar.recording }
        // The input level while a track is armed.
        Rectangle {
            visible: voiceOver.armedTrack >= 0 || bar.recording
            width: 90; height: 6; radius: 2
            color: Style.field
            Rectangle {
                height: parent.height; radius: 2
                width: parent.width * Math.min(1, voiceOver.level)
                color: voiceOver.level > 0.9 ? Style.danger : "#3fae6a"
            }
        }
        BarButton {
            icon: "link"; label: qsTr("Merge Clips")
            enabled: Ui.commandEnabled("audio.mergeRecordings")
            tip: qsTr("Join the selected audio clips into one")
            onClicked: Ui.run("audio.mergeRecordings")
        }
    }
}
