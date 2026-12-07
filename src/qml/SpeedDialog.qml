import QtQuick
import QtQuick.Layouts

// Clip Speed / Duration.
PDialog {
    id: dialog
    // The speed field as a number (a comma decimal too); NaN when empty or unreadable.
    function speedPercent() {
        const t = speedField.text.trim().replace(",", ".")
        const v = t === "" ? NaN : Number(t)
        return v > 0 ? v : NaN
    }
    title: qsTr("Clip Speed / Duration")
    width: 380
    property var ids: []
    // Master clips (the Project panel): the speed new instances get.
    property var paths: []
    function openForMedia(list) {
        paths = list.filter(p => !mediaPool.get(p).isStill)
        ids = []
        if (paths.length === 0) {
            Ui.toast(qsTr("Stills have no speed."))
            return
        }
        speedField.text = Math.round(mediaPool.masterSpeed(paths[0]) * 1000) / 10
        durationField.text = qsTr("for clips placed from now on")
        reverseBox.checked = mediaPool.masterReverse(paths[0])
        open()
        // The one value it is for has the keyboard at once.
        Qt.callLater(() => { speedField.forceActiveFocus(); speedField.selectAll() })
    }
    function openFor(selection) {
        paths = []
        ids = selection
        const clip = timeline.clip(selection[0])
        speedField.text = Math.round((clip.speed || 1) * 1000) / 10
        durationField.text = clip.durationTimecode || ""
        reverseBox.checked = clip.reverse === true
        pitchBox.checked = clip.maintainPitch === true
        qualityBox.currentIndex = [2, 1, 0][clip.stretchQuality || 0]
        modeBox.currentIndex = [1, 2, 3, 0][clip.stretchMode || 0]
        pitchField.value = timeline.clipPitch(selection)
        open()
        // The one value it is for has the keyboard at once.
        Qt.callLater(() => { speedField.forceActiveFocus(); speedField.selectAll() })
    }
    GridLayout {
        width: parent.width
        columns: 2
        rowSpacing: 10
        columnSpacing: 10
        Text { text: qsTr("Speed:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        RowLayout {
            PTextField { id: speedField; Layout.preferredWidth: 80; validator: DoubleValidator { bottom: 0; top: 100000 } }
            Text { text: "%"; color: Style.textDim; renderType: Text.NativeRendering }
        }
        Text { text: qsTr("Duration:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        Text { id: durationField; color: Style.textDim; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        Item { width: 1 }
        PCheckBox { id: reverseBox; text: qsTr("Reverse Speed") }
        Item { width: 1 }
        PCheckBox { id: pitchBox; text: qsTr("Maintain Audio Pitch") }
        // 26.x: how the pitch is kept.
        Text { text: qsTr("Audio Stretching:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering; enabled: pitchBox.checked; opacity: enabled ? 1 : 0.5 }
        PComboBox {
            id: qualityBox
            objectName: "stretchQuality"
            Layout.fillWidth: true
            enabled: pitchBox.checked
            model: [qsTr("Rendered High"), qsTr("Rendered Medium"), qsTr("Legacy")]
        }
        Text { text: qsTr("Algorithm:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering; enabled: pitchBox.checked && qualityBox.currentIndex < 2; opacity: enabled ? 1 : 0.5 }
        PComboBox {
            id: modeBox
            objectName: "stretchMode"
            Layout.fillWidth: true
            enabled: pitchBox.checked && qualityBox.currentIndex < 2
            // Automatic (Premiere 27) goes by Audio Auto-Tagging: dialogue
            // stretches Monophonic, music and the rest Polyphonic.
            model: [qsTr("Automatic"), qsTr("Polyphonic"), qsTr("Monophonic"), qsTr("Percussive")]
        }
        // Premiere 27: shift the pitch while stretching (a Pitch Shifter
        // on the clips' audio).
        Text { text: qsTr("Pitch:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering; enabled: dialog.paths.length === 0; opacity: enabled ? 1 : 0.5 }
        HotNumber {
            id: pitchField
            objectName: "speedPitch"
            Layout.fillWidth: true
            enabled: dialog.paths.length === 0
            from: -24; to: 24; step: 1; decimals: 0; suffix: qsTr(" semitones")
            onEdited: (v) => value = v
        }
        Item { width: 1 }
        PCheckBox { id: rippleBox; text: qsTr("Ripple Edit, Shifting Trailing Clips"); enabled: dialog.paths.length === 0 }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton {
            text: qsTr("OK")
            primary: true
            // An empty or unreadable speed would reach the clips as 0 or NaN.
            enabled: !isNaN(dialog.speedPercent())
            onClicked: {
                const pct = dialog.speedPercent()
                if (isNaN(pct))
                    return
                const speed = Math.min(10000, Math.max(1, pct)) / 100
                if (dialog.paths.length > 0) {
                    mediaPool.setMasterSpeed(dialog.paths, speed, reverseBox.checked)
                    dialog.close()
                    return
                }
                // One undo step for the speed and its options.
                timeline.beginGesture()
                timeline.setSpeed(dialog.ids, speed, reverseBox.checked, rippleBox.checked)
                timeline.setClipValue(dialog.ids, "maintainPitch", pitchBox.checked)
                timeline.setClipValue(dialog.ids, "stretchQuality", [2, 1, 0][qualityBox.currentIndex])
                timeline.setClipValue(dialog.ids, "stretchMode", [3, 0, 1, 2][modeBox.currentIndex])
                timeline.setClipPitch(dialog.ids, pitchField.value)
                timeline.endGesture()
                dialog.close()
            }
        }
    ]
}
