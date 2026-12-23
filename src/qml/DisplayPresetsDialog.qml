import QtQuick
import QtQuick.Layouts

// Timeline Display Settings > Manage Presets: the saved looks of the
// timeline, to apply, rename or delete.
PDialog {
    id: dialog
    title: qsTr("Manage Timeline Display Presets")
    width: 420
    property int picked: -1
    readonly property var presets: { try { return JSON.parse(prefs.timelineDisplayPresets) } catch (e) { return [] } }
    // Every setting a display preset carries.
    readonly property var keys: ["timelineThumbnails", "timelineWaveforms", "timelineShowNames", "timelineBands", "timelineAudioBands",
        "timelineDuplicateFrames", "timelineThroughEdits", "timelineClipMarkers", "timelineSourceNames", "timelineRectified", "timelineWaveformContrast", "timelineShowClipping", "timelineAudioView", "spectrogramScale", "spectrogramScheme", "spectrogramRange", "spectrogramSize",
        "timelineVideoFades", "timelineAudioFades", "timelineAudioClipHeader", "timelineAudioNames", "timelineSoundBadges",
        "timelineChannelLabels", "timelineFxBadges", "timelineProxyBadges", "timelineSequenceLabel",
        "timelineLogWaveforms", "timelineDynamicWaveforms", "timelineTrimComposite", "timelineAnimateHeights",
        "timelineTrackHeight", "timelineVideoHeader", "timelineAudioHeader"]
    function capture(name) {
        const values = {}
        for (const key of keys)
            values[key] = prefs[key]
        const list = presets.filter(p => p.name !== name)
        list.push({ name: name, values: values })
        prefs.set("timelineDisplayPresets", JSON.stringify(list))
    }
    function apply(index) {
        const preset = presets[index]
        if (!preset)
            return
        const values = {}
        for (const key in preset.values)
            if (keys.indexOf(key) >= 0)
                values[key] = preset.values[key]
        prefs.setMany(values)
        toast.show(qsTr("Timeline display preset “%1” applied.").arg(preset.name))
    }
    function remove(index) {
        const list = presets.slice()
        list.splice(index, 1)
        prefs.set("timelineDisplayPresets", JSON.stringify(list))
        picked = -1
    }
    function rename(index, name) {
        name = String(name || "").trim()
        if (!name || index < 0)
            return
        // Two presets of one name can't be told apart: refused.
        if (presets.some((p, i) => i !== index && p.name === name)) {
            Ui.toast(qsTr("A preset named “%1” exists already.").arg(name))
            return
        }
        const list = presets.slice()
        list[index] = { name: name, values: list[index].values }
        prefs.set("timelineDisplayPresets", JSON.stringify(list))
    }

    ColumnLayout {
        width: parent.width
        spacing: 8
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 200
            color: Style.field
            border.color: Style.fieldBorder
            ListView {
                WheelScroller {}
                anchors.fill: parent
                anchors.margins: 1
                clip: true
                model: dialog.presets
                // Up/Down pick, Enter applies.
                activeFocusOnTab: true
                Keys.onUpPressed: dialog.picked = Math.max(0, dialog.picked - 1)
                Keys.onDownPressed: dialog.picked = Math.min(dialog.presets.length - 1, dialog.picked + 1)
                Keys.onReturnPressed: if (dialog.picked >= 0) dialog.apply(dialog.picked)
                delegate: Rectangle {
                    required property var modelData
                    required property int index
                    width: ListView.view.width
                    height: 24
                    color: index === dialog.picked ? Style.accent : "transparent"
                    Text {
                        x: 8
                        anchors.verticalCenter: parent.verticalCenter
                        text: modelData.name
                        color: index === dialog.picked ? Style.accentText : Style.text
                        font.pixelSize: Style.body
                        renderType: Text.NativeRendering
                    }
                    MouseArea { anchors.fill: parent; onClicked: dialog.picked = index; onDoubleClicked: dialog.apply(index) }
                }
            }
            Text {
                anchors.centerIn: parent
                visible: dialog.presets.length === 0
                text: qsTr("No presets yet: use Save Preset… in the wrench menu.")
                color: Style.textDim
                font.pixelSize: Style.small
                renderType: Text.NativeRendering
            }
        }
        RowLayout {
            PButton { text: qsTr("Apply"); enabled: dialog.picked >= 0; onClicked: dialog.apply(dialog.picked) }
            PButton {
                text: qsTr("Rename…")
                enabled: dialog.picked >= 0
                onClicked: { const i = dialog.picked; prompt.ask(qsTr("Rename Preset"), dialog.presets[i].name, (name) => dialog.rename(i, name)) }
            }
            PButton {
                text: qsTr("Delete"); enabled: dialog.picked >= 0
                onClicked: { const i = dialog.picked; confirm.ask(qsTr("Delete preset “%1”?").arg(dialog.presets[i].name), qsTr("This can't be undone."), qsTr("Delete"), () => dialog.remove(i)) }
            }
        }
    }
    buttons: PButton { text: qsTr("Close"); primary: true; onClicked: dialog.close() }
}
