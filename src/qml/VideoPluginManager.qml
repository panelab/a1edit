import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Managing incompatible video plug-ins (OpenFX): every plug-in binary found
// in the OpenFX folders, with a switch. One that crashed A1Edit while it
// loaded or first rendered is switched off and marked; switching it back on
// loads it now. Switching one off takes effect at the next launch, since a
// loaded plug-in can't be unloaded safely; projects that use it keep its
// effects, which then show as "will not render".
PDialog {
    id: manager
    title: qsTr("Video Plug-in Manager")
    width: 540
    bodyHeight: 400
    property var plugins: []
    property string note: ""
    function reload() { plugins = timeline.videoPlugins() }
    function open() {
        note = ""
        reload()
        visible = true
    }
    function setEnabled(file, on) {
        const loaded = timeline.setVideoPluginEnabled(file, on)
        note = on ? (loaded ? qsTr("Loaded: its effects are under Video Effects > OpenFX.") : qsTr("Switched on."))
                  : qsTr("Switched off: it won't load from the next launch.")
        reload()
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 14
        spacing: 8
        Text {
            Layout.fillWidth: true
            text: qsTr("OpenFX plug-ins run inside A1Edit. One that crashes it while loading or on its first frame is switched off here, so the next launch starts cleanly.")
            color: Style.textDim
            font.pixelSize: Style.small
            wrapMode: Text.Wrap
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: Style.field
            border.color: Style.fieldBorder
            Text {
                anchors.centerIn: parent
                visible: manager.plugins.length === 0
                width: parent.width - 40
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: qsTr("No OpenFX plug-ins found. Install them in %1.").arg(Qt.platform.os === "windows" ? "C:\\Program Files\\Common Files\\OFX\\Plugins"
                                                                                : Qt.platform.os === "osx" ? "/Library/OFX/Plugins" : "/usr/OFX/Plugins or ~/OFX/Plugins")
                color: Style.textDim
                font.pixelSize: Style.small
            }
            ListView {
                WheelScroller {}
                objectName: "videoPluginList"
                anchors.fill: parent
                anchors.margins: 1
                clip: true
                model: manager.plugins
                ScrollBar.vertical: PScrollBar {}
                delegate: Item {
                    id: row
                    required property var modelData
                    width: ListView.view.width
                    height: 40
                    PCheckBox {
                        id: toggle
                        x: 10
                        anchors.verticalCenter: parent.verticalCenter
                        text: row.modelData.name
                        checked: row.modelData.enabled
                        onToggled: manager.setEnabled(row.modelData.file, checked)
                    }
                    Text {
                        anchors.left: toggle.right
                        anchors.leftMargin: 10
                        anchors.right: parent.right
                        anchors.rightMargin: 10
                        anchors.verticalCenter: parent.verticalCenter
                        elide: Text.ElideRight
                        text: row.modelData.crashed ? qsTr("Crashed A1Edit; switched off")
                              : !row.modelData.enabled ? qsTr("Off")
                              : row.modelData.loaded ? row.modelData.effects.join(", ")
                              : qsTr("Not loaded (no effects A1Edit can use)")
                        color: row.modelData.crashed ? Style.warning : Style.textDim
                        font.pixelSize: Style.small
                    }
                }
            }
        }
        Text {
            Layout.fillWidth: true
            text: manager.note
            visible: text !== ""
            color: Style.textDim
            font.pixelSize: Style.small
            wrapMode: Text.Wrap
        }
    }
    buttons: PButton { text: qsTr("OK"); primary: true; onClicked: manager.close() }
}
