import QtQuick
import QtQuick.Layouts

// Modify Clip > Audio Channels (#105): built-in layouts plus Custom Channel Maps
// (mixed stereo pairs + mono outputs with omitted unused channels, named presets,
// and opt-in import defaults per source channel count).
PDialog {
    id: dialog
    title: qsTr("Modify Clip")
    width: 480
    property var paths: []
    property int channels: 2
    readonly property var formats: [
        [-1, qsTr("Use Preference (Default Audio Tracks)")],
        [0, qsTr("One Clip (Mono, Stereo, 5.1 or Multichannel)")],
        [1, qsTr("Mono: a Clip per Channel")],
        [2, qsTr("Stereo Pairs")],
        [3, qsTr("Mono as Stereo")],
        [4, qsTr("5.1: Channels 1-6 as L, R, C, LFE, Ls, Rs")],
        [5, qsTr("Custom Channel Map…")]
    ]
    property var customMap: []
    property string presetNameInput: ""
    property bool mixed: false
    property bool touched: false

    function openFor(keys) {
        paths = keys.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://")
                                 && (mediaPool.get(k).hasAudio === true))
        if (paths.length === 0) {
            Ui.toast(qsTr("Select media with sound to modify its audio channels."))
            return
        }
        channels = Math.max(1, mediaPool.get(paths[0]).channels || 2)
        const current = mediaPool.audioFormat(paths[0])
        formatBox.currentIndex = Math.max(0, formats.findIndex(f => f[0] === current))
        const existingMap = mediaPool.audioChannelMap(paths[0])
        customMap = existingMap && existingMap.length > 0
            ? existingMap.slice()
            : (channels >= 2 ? [{ kind: "stereo", left: 0, right: 1 }] : [{ kind: "mono", left: 0, right: 0 }])
        mixed = paths.some(p => mediaPool.audioFormat(p) !== current)
        touched = false
        open()
    }
    function savePreset(name) {
        const trimmed = String(name || "").trim()
        if (!trimmed || customMap.length === 0) return
        const list = (prefs.audioChannelMapPresets || []).filter(p => p.name !== trimmed)
        list.push({ name: trimmed, channels: channels, map: customMap.slice() })
        prefs.set("audioChannelMapPresets", list)
        Ui.toast(qsTr("Saved channel map preset '%1'.").arg(trimmed))
    }
    function setAutoDefault(on) {
        const auto = Object.assign({}, prefs.audioChannelMapAuto || {})
        if (on) auto[String(channels)] = customMap.slice()
        else delete auto[String(channels)]
        prefs.set("audioChannelMapAuto", auto)
    }
    function accept() {
        if (mixed && !touched) {
            close()
            return
        }
        const format = formats[formatBox.currentIndex][0]
        if (format === 5) {
            const res = mediaPool.setAudioChannelMap(paths, customMap)
            if (res.skipped > 0)
                Ui.toast(qsTr("Applied custom channel map to %1 clip(s); skipped %2 incompatible clip(s).").arg(res.applied).arg(res.skipped))
            close()
            return
        }
        const fit = format === 4 ? paths.filter(p => (mediaPool.get(p).channels || 0) >= 6) : paths
        if (fit.length < paths.length)
            Ui.toast(qsTr("5.1 needs media with at least six channels; %n clip(s) left as they were.", "", paths.length - fit.length))
        mediaPool.setAudioFormat(fit, format)
        close()
    }

    ColumnLayout {
        width: parent.width
        spacing: 8
        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: dialog.paths.length > 1 ? qsTr("%n clips", "", dialog.paths.length)
                                          : qsTr("Source channels: %1").arg(dialog.channels)
            color: Style.textDim
        }
        RowLayout {
            Text { text: qsTr("Clip Channel Format:"); color: Style.textDim }
            PComboBox {
                id: formatBox
                objectName: "audioChannelsFormat"
                Layout.fillWidth: true
                boxed: true
                model: dialog.formats.map(f => f[1])
                displayText: dialog.mixed && !dialog.touched ? qsTr("(Mixed)") : currentText
                onActivated: dialog.touched = true
                onCurrentIndexChanged: if (dialog.visible) dialog.touched = true
            }
        }
        // Custom source-to-clip channel map editor (#105).
        ColumnLayout {
            visible: dialog.formats[formatBox.currentIndex] && dialog.formats[formatBox.currentIndex][0] === 5
            Layout.fillWidth: true
            spacing: 6
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                PButton {
                    text: qsTr("+ Stereo Pair")
                    onClicked: {
                        const used = dialog.customMap.reduce((m, r) => Math.max(m, r.kind === "stereo" ? r.right + 1 : r.left + 1), 0)
                        const l = Math.min(dialog.channels - 1, used)
                        const r = Math.min(dialog.channels - 1, l + 1)
                        dialog.customMap = dialog.customMap.concat([{ kind: "stereo", left: l, right: r }])
                        dialog.touched = true
                    }
                }
                PButton {
                    text: qsTr("+ Mono Clip")
                    onClicked: {
                        const used = dialog.customMap.reduce((m, r) => Math.max(m, r.kind === "stereo" ? r.right + 1 : r.left + 1), 0)
                        const l = Math.min(dialog.channels - 1, used)
                        dialog.customMap = dialog.customMap.concat([{ kind: "mono", left: l, right: l }])
                        dialog.touched = true
                    }
                }
                Item { Layout.fillWidth: true }
                PComboBox {
                    visible: (prefs.audioChannelMapPresets || []).length > 0
                    Layout.preferredWidth: 130
                    displayText: qsTr("Load Preset…")
                    model: (prefs.audioChannelMapPresets || []).map(p => p.name)
                    onActivated: (i) => {
                        const p = (prefs.audioChannelMapPresets || [])[i]
                        if (p && p.map) { dialog.customMap = p.map.slice(); dialog.touched = true }
                    }
                }
            }
            Repeater {
                model: dialog.customMap
                RowLayout {
                    required property int index
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: 6
                    Text {
                        text: qsTr("Clip %1 (%2):").arg(index + 1).arg(modelData.kind === "stereo" ? qsTr("Stereo") : qsTr("Mono"))
                        color: Style.text; font.pixelSize: Style.small; Layout.preferredWidth: 96
                    }
                    Text {
                        Layout.fillWidth: true
                        text: modelData.kind === "stereo"
                            ? qsTr("Source Ch %1 + Ch %2").arg(modelData.left + 1).arg(modelData.right + 1)
                            : qsTr("Source Ch %1").arg(modelData.left + 1)
                        color: Style.textDim; font.pixelSize: Style.small
                    }
                    PButton {
                        text: "−"; implicitWidth: 22
                        onClicked: {
                            const next = dialog.customMap.slice()
                            const r = Object.assign({}, next[index])
                            r.left = Math.max(0, r.left - 1)
                            r.right = r.kind === "stereo" ? Math.min(dialog.channels - 1, r.left + 1) : r.left
                            next[index] = r; dialog.customMap = next; dialog.touched = true
                        }
                    }
                    PButton {
                        text: "+"; implicitWidth: 22
                        onClicked: {
                            const next = dialog.customMap.slice()
                            const r = Object.assign({}, next[index])
                            r.left = Math.min(dialog.channels - 1, r.left + 1)
                            r.right = r.kind === "stereo" ? Math.min(dialog.channels - 1, r.left + 1) : r.left
                            next[index] = r; dialog.customMap = next; dialog.touched = true
                        }
                    }
                    IconButton {
                        icon: "close"; iconSize: 10; tip: qsTr("Omit this clip")
                        onClicked: {
                            dialog.customMap = dialog.customMap.filter((_, i) => i !== index)
                            dialog.touched = true
                        }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                PTextField {
                    id: presetNameField
                    Layout.fillWidth: true
                    placeholderText: qsTr("Preset name (e.g. 8ch Field Mix + Lavs)")
                }
                PButton { text: qsTr("Save Preset"); onClicked: { dialog.savePreset(presetNameField.text); presetNameField.text = "" } }
            }
            PCheckBox {
                text: qsTr("Auto-apply on import for %1-channel media").arg(dialog.channels)
                checked: !!(prefs.audioChannelMapAuto && prefs.audioChannelMapAuto[String(dialog.channels)])
                onToggled: dialog.setAutoDefault(checked)
            }
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: qsTr("Applies the next time the media is edited into a sequence. Existing timeline edits keep their original mapping.")
            color: Style.textFaint
            font.pixelSize: Style.small
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { objectName: "audioChannelsOk"; text: qsTr("OK"); primary: true; onClicked: dialog.accept() }
    ]
}
