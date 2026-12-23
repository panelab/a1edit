import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Premiere's Reference Monitor: a still of the sequence at a frame I pick,
// to match color and framing against while the Program Monitor moves on.
// Gang to Program makes it follow the playhead whenever it stops.
Rectangle {
    id: reference
    color: Style.monitorBack
    property bool ganged: false
    Timer {
        id: follow
        interval: 250
        onTriggered: if (reference.ganged && !program.playing && reference.visible) Ui.run("view.setReference")
    }
    Connections { target: program; function onPositionChanged() { if (reference.ganged) follow.restart() } }
    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Image {
                anchors.fill: parent
                anchors.margins: 6
                fillMode: Image.PreserveAspectFit
                cache: false
                // Decoded off the GUI thread at the size shown (each stop of a
                // ganged playhead loaded a full-resolution file here).
                asynchronous: true
                retainWhileLoading: true
                sourceSize: Qt.size(Math.max(1, width * Ui.devicePixelRatio), Math.max(1, height * Ui.devicePixelRatio))
                source: Ui.referenceFrame !== "" ? (Ui.referenceFrame.startsWith("/") ? "file://" : "file:///") + Ui.referenceFrame + "?" + Ui.referenceAt : ""
            }
            Text {
                anchors.centerIn: parent
                visible: Ui.referenceFrame === ""
                text: qsTr("Set a reference frame to compare against.")
                color: Style.textFaint
                font.pixelSize: Style.body
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 32
            color: Style.header
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 8
                anchors.rightMargin: 6
                spacing: 6
                Text {
                    Layout.fillWidth: true
                    text: Ui.referenceAt >= 0 ? (timeline.displayFormat, timeline.timecode(Ui.referenceAt)) : "--:--:--:--"
                    color: Style.accentInk
                    font.pixelSize: Style.body
                    font.features: { "tnum": 1 }
                }
                PCheckBox { text: qsTr("Gang to Program"); checked: reference.ganged; onToggled: { reference.ganged = checked; if (checked) Ui.run("view.setReference") } }
                PButton { text: qsTr("Set to Current Frame"); onClicked: Ui.run("view.setReference") }
                PButton { text: qsTr("Go To"); enabled: Ui.referenceAt >= 0; onClicked: program.seek(Ui.referenceAt) }
            }
        }
    }
}
