import QtQuick
import QtQuick.Layouts

// Effect Controls > Save Preset: a name, Premiere's three types for what
// happens to keyframes on a clip of another length, and a description.
// The Effects panel's Preset Properties reuses it on a saved preset.
PDialog {
    id: dialog
    objectName: "savePresetDialog"
    title: editPath !== "" ? qsTr("Preset Properties") : qsTr("Save Preset")
    // The saved preset being edited (Preset Properties), "" when saving.
    property string editPath: ""
    width: 420
    property int clipId: 0
    property var indexes: []
    property string type: "scale"
    property alias name: nameField.text
    property alias description: descriptionField.text
    function openDialog(id, list) {
        const clip = timeline.clip(id)
        if (!clip || !clip.effects || list.length === 0)
            return
        clipId = id
        indexes = list
        editPath = ""
        type = "scale"
        nameField.text = list.length === 1 ? clip.effects[list[0]].name : qsTr("Preset")
        descriptionField.text = ""
        open()
        nameField.forceActiveFocus()
        nameField.selectAll()
    }
    // `preset`: an entry of library.presets.
    function openProperties(preset) {
        if (!preset || !preset.path)
            return
        editPath = preset.path
        type = preset.type === "in" || preset.type === "out" ? preset.type : "scale"
        nameField.text = preset.name
        descriptionField.text = preset.description || ""
        open()
        nameField.forceActiveFocus()
        nameField.selectAll()
    }
    function apply(replace) {
        const name = nameField.text.trim()
        if (name === "")
            return
        // A new preset with a name already taken asks before replacing it
        // (the file was overwritten without a word).
        if (editPath === "" && !replace && library.presets.some(p => p.name === name)) {
            confirm.ask(qsTr("Replace the preset “%1”?").arg(name), qsTr("A preset with this name exists."), qsTr("Replace"), () => dialog.apply(true))
            return
        }
        if (editPath !== "" ? library.setPresetProperties(editPath, name, type, descriptionField.text)
                            : library.savePreset(name, clipId, indexes, type, descriptionField.text))
            close()
    }
    ColumnLayout {
        width: parent.width
        spacing: 10
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            Text { text: qsTr("Name:"); color: Style.text; font.pixelSize: Style.body }
            PTextField {
                id: nameField
                objectName: "presetName"
                Layout.fillWidth: true
                onAccepted: dialog.apply()
            }
        }
        Text { text: qsTr("Type"); color: Style.text; font.pixelSize: Style.body; font.bold: true }
        Repeater {
            model: [
                { key: "scale", label: qsTr("Scale"), tip: qsTr("Keyframes stretch to fit the clip's length.") },
                { key: "in", label: qsTr("Anchor to In Point"), tip: qsTr("Keyframes keep their distance from the clip's first frame.") },
                { key: "out", label: qsTr("Anchor to Out Point"), tip: qsTr("Keyframes keep their distance from the clip's last frame.") }
            ]
            // Radio buttons: one of the three (check boxes faked it, and a click
            // on the ticked one unticked it).
            PRadio {
                required property var modelData
                objectName: "presetType_" + modelData.key
                Layout.leftMargin: 8
                text: modelData.label
                source: () => dialog.type === modelData.key
                onClicked: dialog.type = modelData.key
                PTip { visible: parent.hovered; text: parent.modelData.tip }
            }
        }
        Text { text: qsTr("Description:"); color: Style.text; font.pixelSize: Style.body }
        PTextField {
            id: descriptionField
            objectName: "presetDescription"
            Layout.fillWidth: true
            onAccepted: dialog.apply()
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("OK"); primary: true; enabled: nameField.text.trim() !== ""; onClicked: dialog.apply() }
    ]
}
