import QtQuick
import QtQuick.Layouts

// Audio Gain (G): set, adjust, or normalize the selected audio clips, or
// with the Project panel active the picked master clips (every instance),
// showing the loudest peak they play.
PDialog {
    id: dialog
    title: qsTr("Audio Gain")
    width: 420
    property var ids: []
    // Master clips (the Project panel): their media paths, with ids empty.
    property var paths: []
    property real peak: -96
    property int mode: 2
    property alias lufsTarget: lufsField.text
    function openForMedia(list) {
        paths = list.filter(p => mediaPool.get(p).hasAudio !== false)
        if (mode === 3)
            mode = 2 // loudness goes through the clips' Volume
        ids = []
        if (paths.length === 0) {
            Ui.toast(qsTr("Pick master clips with sound to change their gain."))
            return
        }
        setField.text = String(Math.round(timeline.masterAudioGain(paths[0]) * 10) / 10)
        // The dialog shows at once; the peak (which decodes the files) is
        // measured just after it has drawn, "…" until then.
        peak = NaN
        open()
        measureTimer.restart()
    }
    // The peak the instances play: the file's, with the gain it has, or
    // the loudest of the clips.
    // Decoded on a worker; peakMeasured fills it in ("…" until then).
    property int measuring: 0
    function measure() {
        measuring = paths.length > 0 ? timeline.measurePeakLater([], paths) : timeline.measurePeakLater(ids, [])
    }
    Connections {
        target: timeline
        function onPeakMeasured(token, db) {
            if (token === dialog.measuring) {
                dialog.measuring = 0
                dialog.peak = db
            }
        }
    }
    // The blocking read, for OK pressed before the worker is back.
    function measureNow() {
        let loudest = -96
        if (paths.length > 0)
            for (const p of paths)
                loudest = Math.max(loudest, timeline.mediaPeakDb(p) + timeline.masterAudioGain(p))
        else
            for (const id of ids)
                loudest = Math.max(loudest, timeline.peakDb(id))
        peak = loudest
    }
    Timer { id: measureTimer; interval: 50; onTriggered: if (dialog.visible) dialog.measure() }
    // A typed number, with a comma decimal as a point; NaN for anything else.
    function num(text) {
        const t = String(text).trim().replace(",", ".")
        return t === "" || !/^[-+]?(\d+\.?\d*|\.\d+)$/.test(t) ? NaN : Number(t)
    }
    function apply(db, relative) {
        if (paths.length > 0)
            timeline.setMasterAudioGain(paths, db, relative)
        else
            timeline.setAudioLevel(ids, db, relative)
    }
    function openFor(selection) {
        paths = []
        ids = selection.filter(id => !timeline.clipIsVideo(id))
        if (ids.length === 0) {
            Ui.toast(qsTr("Select audio clips to change their gain."))
            return
        }
        peak = NaN
        open()
        measureTimer.restart()
    }
    GridLayout {
        width: parent.width
        columns: 2
        rowSpacing: 8
        columnSpacing: 10
        // Radio-like: a click picks this mode (clicking the picked one keeps
        // it), and every box follows dialog.mode again.
        component Choice: PCheckBox {
            property int value
            source: () => dialog.mode === value
            onToggled: dialog.mode = value
        }
        Choice { id: setChoice; value: 0; text: qsTr("Set Gain to:") }
        RowLayout { PTextField { id: setField; Layout.preferredWidth: 70; text: "0"; enabled: dialog.mode === 0; validator: DoubleValidator { locale: "C" } } Text { text: "dB"; color: Style.textDim } }
        Choice { value: 1; text: qsTr("Adjust Gain by:") }
        RowLayout { PTextField { id: adjustField; Layout.preferredWidth: 70; text: "0"; enabled: dialog.mode === 1; validator: DoubleValidator { locale: "C" } } Text { text: "dB"; color: Style.textDim } }
        Choice { value: 2; text: qsTr("Normalize Max Peak to:") }
        RowLayout { PTextField { id: peakField; Layout.preferredWidth: 70; text: "-1"; enabled: dialog.mode === 2; validator: DoubleValidator { locale: "C" } } Text { text: "dB"; color: Style.textDim } }
        // Each clip to the same integrated loudness (BS.1770), through its
        // Volume, as Essential Sound's Auto-Match.
        Choice { value: 3; text: qsTr("Normalize Loudness to:"); enabled: dialog.paths.length === 0 }
        RowLayout { PTextField { id: lufsField; objectName: "gainLufsField"; Layout.preferredWidth: 70; text: "-23"; enabled: dialog.mode === 3 } Text { text: "LUFS"; color: Style.textDim } }
        Text { Layout.columnSpan: 2; Layout.topMargin: 6; text: isNaN(dialog.peak) ? qsTr("Peak Amplitude: measuring…") : qsTr("Peak Amplitude: %1 dB").arg(dialog.peak.toFixed(1)); color: Style.textDim; font.pixelSize: Style.small }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton {
            text: qsTr("OK")
            // A field that isn't a number gives no gain to anything.
            enabled: !isNaN(dialog.num(dialog.mode === 0 ? setField.text : dialog.mode === 1 ? adjustField.text : dialog.mode === 3 ? lufsField.text : peakField.text))
            primary: true
            onClicked: {
                if (dialog.mode === 0)
                    dialog.apply(dialog.num(setField.text), false)
                else if (dialog.mode === 1)
                    dialog.apply(dialog.num(adjustField.text), true)
                else if (dialog.mode === 3)
                    timeline.matchLoudnessLater(dialog.ids, dialog.num(lufsField.text))   // measured on a worker
                else {
                    if (isNaN(dialog.peak))
                        dialog.measureNow()
                    dialog.apply(dialog.num(peakField.text) - dialog.peak, true)
                }
                dialog.close()
            }
        }
    ]
}
