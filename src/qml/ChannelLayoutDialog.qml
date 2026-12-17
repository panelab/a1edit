import QtQuick
import QtQuick.Layouts

// Sequence Settings > Audio > Channel Layout…, as Premiere's Request Layout:
// pick the input type (mono, stereo, 5.1, quad, 7.1, first-order Ambisonics)
// or build a custom layout, naming each channel and adding or removing
// channels, and keep layouts as presets. OK hands the mix back as
// sequence settings (audioMix, audioChannels, channelLayout, channelLabels).
PDialog {
    id: dialog
    objectName: "channelLayoutDialog"
    title: qsTr("Channel Layout")
    width: 420
    // Called with the settings to merge when OK is pressed.
    property var onApply: null
    // The input types: the mix each one asks for and its channel names.
    readonly property var types: [
        { id: "mono", name: qsTr("Mono"), mix: "mono", labels: ["M"] },
        { id: "stereo", name: qsTr("Stereo"), mix: "stereo", labels: ["L", "R"] },
        { id: "5.1", name: "5.1", mix: "5.1", labels: ["L", "R", "C", "LFE", "Ls", "Rs"] },
        { id: "quad", name: qsTr("Quad (4.0)"), mix: "multichannel", labels: ["L", "R", "Ls", "Rs"] },
        { id: "7.1", name: "7.1", mix: "multichannel", labels: ["L", "R", "C", "LFE", "Ls", "Rs", "Lrs", "Rrs"] },
        { id: "ambix1", name: qsTr("Ambisonics, 1st order (AmbiX)"), mix: "multichannel", labels: ["W", "Y", "Z", "X"] },
        { id: "custom", name: qsTr("Custom"), mix: "multichannel", labels: [] }
    ]
    property string type: "stereo"
    property var labels: ["L", "R"]
    readonly property bool custom: type === "custom"
    readonly property var presets: prefs.channelLayoutPresets || []

    // Opens on a sequence's settings (a map with audioMix, audioChannels,
    // channelLayout, channelLabels and channelNames).
    function typeFor(settings) {
        const mix = settings.audioMix || "stereo"
        const layout = settings.channelLayout || ""
        return layout !== "" ? layout : mix === "multichannel" ? "custom" : mix
    }
    // The channel names a settings map stands for (the form's own, before
    // the sequence has them as channelNames).
    function namesFor(settings) {
        const id = typeFor(settings)
        if (id === "custom" && (settings.channelLabels || []).length === settings.audioChannels)
            return Array.from(settings.channelLabels)
        const named = (types.find(t => t.id === id) || {}).labels || []
        return named.length > 0 ? named.slice()
             : Array.from({ length: Math.max(1, settings.audioChannels || 2) }, (_, i) => String(i + 1))
    }
    function openFor(settings, apply) {
        onApply = apply
        type = typeFor(settings)
        labels = namesFor(settings)
        presetName.text = ""
        open()
    }
    function pickType(id) {
        type = id
        const t = types.find(x => x.id === id)
        if (t && t.labels.length > 0)
            labels = t.labels.slice()
        else if (labels.length < 2)
            labels = ["1", "2"]
    }
    // Editing a name or the count makes the layout custom.
    function setLabel(index, text) {
        const list = labels.slice()
        list[index] = text.trim().substring(0, 12) || String(index + 1)
        type = "custom"
        labels = list
    }
    function addChannel() {
        if (labels.length >= 32)
            return
        type = "custom"
        labels = labels.concat([String(labels.length + 1)])
    }
    function removeChannel(index) {
        if (labels.length <= 1)
            return
        const list = labels.slice()
        list.splice(index, 1)
        type = "custom"
        labels = list
    }
    function savePreset() {
        const name = presetName.text.trim()
        if (name === "")
            return
        const list = presets.filter(p => p.name !== name)
        list.push({ name: name, type: type, labels: labels.slice() })
        prefs.set("channelLayoutPresets", list)
        presetName.text = ""
        Ui.toast(qsTr("Saved channel layout preset '%1'.").arg(name))
    }
    function loadPreset(index) {
        const p = presets[index]
        if (!p)
            return
        type = p.type || "custom"
        labels = Array.from(p.labels || [])
    }
    function deletePreset(index) {
        const list = presets.slice()
        list.splice(index, 1)
        prefs.set("channelLayoutPresets", list)
    }
    // The settings for this layout: the named ones keep their own mix; a
    // custom one with one or two channels is still multichannel (its names
    // stay).
    function result() {
        const t = types.find(x => x.id === type)
        if (!custom && t && t.mix !== "multichannel")
            return { audioMix: t.mix, audioChannels: t.labels.length, channelLayout: "", channelLabels: [] }
        return { audioMix: "multichannel", audioChannels: labels.length, channelLayout: type,
                 channelLabels: custom ? labels.slice() : [] }
    }
    function apply() {
        if (onApply)
            onApply(result())
        close()
    }

    ColumnLayout {
        width: parent.width
        spacing: 10
        RowLayout {
            spacing: 8
            Text { text: qsTr("Input Type:"); color: Style.text; font.pixelSize: Style.body }
            PComboBox {
                objectName: "channelLayoutType"
                Layout.fillWidth: true
                boxed: true
                model: dialog.types.map(t => t.name)
                currentIndex: Math.max(0, dialog.types.findIndex(t => t.id === dialog.type))
                onActivated: (index) => dialog.pickType(dialog.types[index].id)
            }
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: dialog.custom ? qsTr("Name each channel; the names show in the mixer, its routing and the meters.")
                                : qsTr("Edit a name, or add or remove a channel, to make a custom layout.")
            color: Style.textDim
            font.pixelSize: Style.small
        }
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(8, dialog.labels.length) * 28 + 4
            color: Style.field
            border.color: Style.fieldBorder
            ListView {
                id: channelList
                objectName: "channelLayoutList"
                anchors.fill: parent
                anchors.margins: 2
                clip: true
                // Keyed on the count: renaming a channel keeps its row (and
                // the field's focus).
                model: dialog.labels.length
                delegate: RowLayout {
                    required property int index
                    width: channelList.width
                    height: 28
                    spacing: 8
                    Text {
                        Layout.leftMargin: 6
                        Layout.preferredWidth: 70
                        text: qsTr("Channel %1").arg(index + 1)
                        color: Style.textDim
                        font.pixelSize: Style.small
                    }
                    PTextField {
                        objectName: "channelLabel" + index
                        Layout.fillWidth: true
                        text: dialog.labels[index] || ""
                        maximumLength: 12
                        onEditingFinished: if (text.trim() !== dialog.labels[index]) dialog.setLabel(index, text)
                    }
                    IconButton {
                        objectName: "removeChannel" + index
                        icon: "close"
                        iconSize: 10
                        tip: qsTr("Remove channel")
                        enabled: dialog.labels.length > 1
                        onClicked: dialog.removeChannel(index)
                    }
                }
            }
        }
        RowLayout {
            PButton {
                objectName: "addChannel"
                text: qsTr("Add Channel")
                enabled: dialog.labels.length < 32
                onClicked: dialog.addChannel()
            }
            Item { Layout.fillWidth: true }
            Text { text: qsTr("%n channel(s)", "", dialog.labels.length); color: Style.textDim; font.pixelSize: Style.small }
        }
        Rectangle { Layout.fillWidth: true; height: 1; color: Style.line }
        RowLayout {
            spacing: 8
            PComboBox {
                objectName: "channelLayoutPresets"
                Layout.fillWidth: true
                boxed: true
                enabled: dialog.presets.length > 0
                displayText: dialog.presets.length > 0 ? qsTr("Load Preset…") : qsTr("No presets saved")
                model: dialog.presets.map(p => p.name)
                onActivated: (index) => dialog.loadPreset(index)
            }
            PButton {
                text: qsTr("Delete Preset")
                enabled: dialog.presets.some(p => p.name === presetName.text.trim())
                onClicked: dialog.deletePreset(dialog.presets.findIndex(p => p.name === presetName.text.trim()))
            }
        }
        RowLayout {
            spacing: 8
            PTextField {
                id: presetName
                objectName: "channelLayoutPresetName"
                Layout.fillWidth: true
                placeholderText: qsTr("Preset name")
                onAccepted: dialog.savePreset()
            }
            PButton {
                objectName: "saveChannelLayoutPreset"
                text: qsTr("Save Preset")
                enabled: presetName.text.trim() !== ""
                onClicked: dialog.savePreset()
            }
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { objectName: "channelLayoutOk"; text: qsTr("OK"); primary: true; onClicked: dialog.apply() }
    ]
}
