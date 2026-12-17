import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Premiere's Audio Plug-in Manager: the folders searched for third-party
// VST3 and LADSPA plug-ins,
// Add and Remove, Scan for Plug-ins, and every audio effect, built in or
// found, with a switch. Turning one off takes it out of the Effects panel
// and the mixer's effect slots, as in Premiere; clips that use it keep it.
PDialog {
    id: manager
    title: qsTr("Audio Plug-in Manager")
    width: 520
    bodyHeight: 460
    property var catalog: []
    property var disabled: []
    property var scanFailures: []
    readonly property var folders: Array.from(prefs.audioPluginFolders || [])
    property string scanNote: ""
    // dlopen / VST3 probe runs on a worker; pluginsScanned reports.
    function removeFolder(path) {
        prefs.set("audioPluginFolders", folders.filter(f => f !== path))
        scan()
    }
    function scan() {
        scanNote = qsTr("Scanning…")
        timeline.scanAudioPluginsLater(folders)
    }
    Connections {
        target: timeline
        function onPluginsScanned(added) {
            if (manager.scanNote === "") {
                if (manager.visible)
                    manager.reload()
                return
            }
            manager.scanFailures = timeline.audioPluginFailures()
            manager.scanNote = qsTr("Scanned: %n new plug-in(s), %1 total (%2 failed).", "", added).arg(timeline.audioPlugins().length).arg(manager.scanFailures.length)
            manager.reload()
        }
    }
    function reload() {
        catalog = timeline.audioEffectCatalog().slice().sort((a, b) => a.category === b.category ? a.name.localeCompare(b.name) : a.category.localeCompare(b.category))
        scanFailures = timeline.audioPluginFailures()
    }
    function open() {
        scanNote = ""
        reload()
        const saved = prefs.audioDisabledEffects
        disabled = saved ? Array.from(saved) : []
        visible = true
    }
    function setEnabled(type, on) {
        const next = disabled.filter(t => t !== type)
        if (!on)
            next.push(type)
        disabled = next
        prefs.set("audioDisabledEffects", next)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 14
        spacing: 8
        Text { text: qsTr("Plug-in folders (VST3 & LADSPA)"); color: Style.text; font.pixelSize: Style.body; font.weight: Font.DemiBold }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 84
            color: Style.field
            border.color: Style.fieldBorder
            ListView {
                WheelScroller {}
                objectName: "pluginFolders"
                anchors.fill: parent
                anchors.margins: 1
                clip: true
                model: timeline.audioPluginFolders(manager.folders).length ? timeline.audioPluginFolders(manager.folders) : [qsTr("(no plug-in folders on this system yet)")]
                delegate: Rectangle {
                    required property string modelData
                    width: ListView.view.width
                    height: 22
                    color: folderMouse.containsMouse ? Style.hover : "transparent"
                    Text { x: 8; anchors.verticalCenter: parent.verticalCenter; width: parent.width - 80; text: modelData; color: Style.text; font.pixelSize: Style.small; elide: Text.ElideMiddle }
                    MouseArea { id: folderMouse; anchors.fill: parent; hoverEnabled: true }
                    PButton {
                        anchors.right: parent.right
                        anchors.rightMargin: 4
                        anchors.verticalCenter: parent.verticalCenter
                        visible: manager.folders.includes(modelData)
                        text: qsTr("Remove")
                        enabled: !timeline.scanningPlugins
                        onClicked: manager.removeFolder(modelData)
                    }
                }
            }
        }
        RowLayout {
            spacing: 8
            PButton {
                enabled: !timeline.scanningPlugins
                text: qsTr("Add…")
                onClicked: win.chooseFolder(qsTr("Add Plug-in Folder"), (path) => {
                    if (!manager.folders.includes(path))
                        prefs.set("audioPluginFolders", manager.folders.concat([path]))
                    manager.scan()
                })
            }
            PButton { objectName: "scanPlugins"; text: qsTr("Scan for Plug-ins"); enabled: !timeline.scanningPlugins; onClicked: manager.scan() }
            Text { Layout.fillWidth: true; text: manager.scanNote; color: Style.textDim; font.pixelSize: Style.small; elide: Text.ElideRight }
        }
        Text {
            Layout.fillWidth: true
            text: qsTr("Find scanned effects under Audio Effects > Plugins, grouped by format and vendor. Turning one off hides it in Effects and the Audio Track Mixer.")
            color: Style.textDim
            font.pixelSize: Style.small
            wrapMode: Text.Wrap
        }
        ListView {
            objectName: "pluginFailures"
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, 84)
            visible: count > 0
            clip: true
            model: manager.scanFailures
            ScrollBar.vertical: PScrollBar {}
            delegate: Text {
                required property var modelData
                width: ListView.view.width - 12
                text: qsTr("%1 — %2").arg(modelData.bundle).arg(modelData.reason)
                color: Style.text
                font.pixelSize: Style.small
                wrapMode: Text.WrapAnywhere
                textFormat: Text.PlainText
            }
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.fillHeight: true
            color: Style.field
            border.color: Style.fieldBorder
            ListView {
                WheelScroller {}
                id: list
                objectName: "pluginList"
                anchors.fill: parent
                anchors.margins: 1
                clip: true
                model: manager.catalog
                ScrollBar.vertical: PScrollBar {}
                delegate: Column {
                    required property var modelData
                    required property int index
                    // A category heading over the first effect in it.
                    readonly property bool heading: index === 0 || manager.catalog[index - 1].category !== modelData.category
                    width: ListView.view.width
                    Rectangle {
                        visible: parent.heading
                        width: parent.width
                        height: 22
                        color: Style.header
                        Text { x: 8; anchors.verticalCenter: parent.verticalCenter; text: modelData.category; color: Style.textDim; font.pixelSize: Style.small; font.weight: Font.DemiBold }
                    }
                    PCheckBox {
                        x: 12
                        height: 24
                        text: modelData.name
                        source: () => !manager.disabled.includes(modelData.type)
                        onToggled: manager.setEnabled(modelData.type, checked)
                    }
                }
            }
        }
        RowLayout {
            spacing: 8
            PButton { text: qsTr("Enable All"); onClicked: { manager.disabled = []; prefs.set("audioDisabledEffects", []) } }
            PButton {
                text: qsTr("Disable All")
                onClicked: {
                    manager.disabled = manager.catalog.map(e => e.type)
                    prefs.set("audioDisabledEffects", manager.disabled)
                }
            }
            Item { Layout.fillWidth: true }
            Text {
                text: qsTr("%1 of %2 enabled").arg(manager.catalog.length - manager.disabled.filter(t => manager.catalog.some(e => e.type === t)).length).arg(manager.catalog.length)
                color: Style.textDim
                font.pixelSize: Style.small
            }
        }
    }
    buttons: PButton { text: qsTr("OK"); primary: true; onClicked: manager.close() }
}
