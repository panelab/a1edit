import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
Rectangle {
    id: reference; color: Style.monitorBack
    property bool ganged: false
    Timer { id: follow; interval: 250; onTriggered: if (reference.ganged && !program.playing && reference.visible) Ui.run("view.setReference") }
    Connections { target: program; function onPositionChanged() { if (reference.ganged) follow.restart() } }
    ColumnLayout {
        anchors.fill: parent; spacing: 0
        Item {
            Layout.fillWidth: true; Layout.fillHeight: true
            Image {
                anchors.fill: parent; anchors.margins: 6; fillMode: Image.PreserveAspectFit; cache: false; asynchronous: true; retainWhileLoading: true
                sourceSize: Qt.size(Math.max(1, width * Ui.devicePixelRatio), Math.max(1, height * Ui.devicePixelRatio))
                source: Ui.referenceFrame !== "" ? (Ui.referenceFrame.startsWith("/") ? "file://" : "file:///") + Ui.referenceFrame + "?" + Ui.referenceAt : ""
            }
            Text {
                anchors.centerIn: parent; visible: Ui.referenceFrame === ""; text: qsTr("Set a reference frame to compare against."); color: Style.textFaint
                font.pixelSize: Style.body
            }
        }
        Rectangle {
            Layout.fillWidth: true; Layout.preferredHeight: 32; color: Style.header
            RowLayout {
                anchors.fill: parent; anchors.leftMargin: 8; anchors.rightMargin: 6; spacing: 6
                Text {
                    Layout.fillWidth: true; text: Ui.referenceAt >= 0 ? (timeline.displayFormat, timeline.timecode(Ui.referenceAt)) : "--:--:--:--"
                    color: Style.accent; font.pixelSize: Style.body
                    font.features: { "tnum": 1 }
                }
                PCheckBox { text: qsTr("Gang to Program"); checked: reference.ganged; onToggled: { reference.ganged = checked; if (checked) Ui.run("view.setReference") } }
                PButton { text: qsTr("Set to Current Frame"); onClicked: Ui.run("view.setReference") }
                PButton { text: qsTr("Go To"); enabled: Ui.referenceAt >= 0; onClicked: program.seek(Ui.referenceAt) }
            }
        }
    }
}
