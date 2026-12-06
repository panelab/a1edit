import QtQuick
import QtQuick.Layouts

// Captions > Create Captions from Transcript: how the transcript breaks
// into captions. A caption preset, the format (a new caption track of that
// standard, on a stream when it has them) and its style; maximum length
// per line, single or double lines, a minimum duration, a gap between
// captions, or one word per caption; and the whole transcript or just the
// words picked in it.
PDialog {
    id: dialog
    title: qsTr("Create Captions")
    width: 460
    readonly property var standards: [
        { value: "", label: qsTr("Subtitle (this track)") }, { value: "subtitle", label: qsTr("Subtitle (new track)") },
        { value: "cea608", label: qsTr("CEA-608") }, { value: "cea708", label: qsTr("CEA-708") },
        { value: "teletext", label: qsTr("Teletext") }, { value: "opensubtitling", label: qsTr("EBU Subtitle (Open Subtitling)") },
        { value: "op42", label: qsTr("OP-42") }, { value: "op47", label: qsTr("OP-47") }
    ]
    readonly property string format: standards[Math.max(0, formatBox.currentIndex)].value
    readonly property var info: visible ? timeline.captionFormatInfo(format === "" ? "subtitle" : format) : ({})
    // Presets: [name, max chars, lines (1/2), single word, format index].
    readonly property var presets: [
        [qsTr("Subtitle Default"), 42, 2, false, 0], [qsTr("Single Line"), 32, 1, false, 0],
        [qsTr("Social (One Word)"), 42, 1, true, 0], [qsTr("Broadcast CEA-608"), 32, 2, false, 2],
        [qsTr("Teletext"), 37, 2, false, 4]
    ]
    function applyPreset(index) {
        const p = presets[index]
        maxField.text = String(p[1])
        linesBox.currentIndex = p[2] === 1 ? 1 : 0
        wordBox.checked = p[3]
        formatBox.currentIndex = p[4]
    }
    // The transcript words picked in the Text panel, as frames, or null.
    readonly property var pickedRange: {
        if (!visible || !textPanel.transcriptPicked)
            return null
        const w = transcriptTools.words(), v = textPanel.pickedWords()
        return v && v.to < w.length ? { from: w[v.from].start, to: w[v.to].end } : null
    }
    function openNew() {
        maxField.text = String(prefs.captionsMaxChars || 42)
        minField.text = String(prefs.captionsMinSeconds || 0)
        gapField.text = String(prefs.captionsGapFrames || 0)
        linesBox.currentIndex = prefs.captionsLines === 1 ? 1 : 0
        wordBox.checked = prefs.captionsSingleWord === true
        replaceBox.checked = false
        formatBox.currentIndex = 0
        styleBox.currentIndex = 0
        rangeBox.checked = false
        open()
    }
    GridLayout {
        width: parent.width
        columns: 2
        rowSpacing: 10
        columnSpacing: 10
        Text { text: qsTr("Caption preset:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        PComboBox { id: presetBox; objectName: "captionsPreset"; Layout.fillWidth: true; model: dialog.presets.map(p => p[0]); onActivated: (index) => dialog.applyPreset(index) }
        Text { text: qsTr("Format:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        PComboBox { id: formatBox; objectName: "captionsFormat"; Layout.fillWidth: true; model: dialog.standards.map(s => s.label) }
        Text { text: qsTr("Stream:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering; visible: streamBox.visible }
        PComboBox { id: streamBox; objectName: "captionsStream"; Layout.fillWidth: true; visible: dialog.format !== "" && (dialog.info.streams || []).length > 0; model: dialog.info.streams || [] }
        Text { text: qsTr("Style:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        PComboBox {
            id: styleBox
            objectName: "captionsStyle"
            Layout.fillWidth: true
            readonly property var styles: dialog.visible ? timeline.captionStyles : []
            model: [qsTr("None")].concat(styles.map(st => st.name))
        }
        Text { text: qsTr("Maximum length in characters:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        PTextField { id: maxField; objectName: "captionsMaxChars"; enabled: !wordBox.checked; Layout.preferredWidth: 70; validator: IntValidator { bottom: 16; top: 200 } }
        Text { text: qsTr("Minimum duration in seconds:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        PTextField { id: minField; Layout.preferredWidth: 70; validator: DoubleValidator { bottom: 0; top: 10 } }
        Text { text: qsTr("Gap between captions (frames):"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        PTextField { id: gapField; Layout.preferredWidth: 70; validator: IntValidator { bottom: 0; top: 60 } }
        Text { text: qsTr("Lines:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
        PComboBox { id: linesBox; enabled: !wordBox.checked; Layout.preferredWidth: 140; model: [qsTr("Double"), qsTr("Single")] }
        PCheckBox { id: wordBox; objectName: "captionsSingleWord"; text: qsTr("Single word (one word per caption)"); Layout.columnSpan: 2 }
        PCheckBox { id: replaceBox; text: qsTr("Replace existing captions"); enabled: dialog.format === ""; Layout.columnSpan: 2 }
        PCheckBox { id: rangeBox; objectName: "captionsPickedOnly"; text: qsTr("Only the words picked in the transcript"); enabled: dialog.pickedRange !== null; Layout.columnSpan: 2 }
    }
    function apply() {
        // Kept in the fields' ranges (an out-of-range value went straight in
        // and became the saved default).
        const num = (t, d) => { const v = Number(String(t).trim().replace(",", ".")); return String(t).trim() === "" || isNaN(v) ? d : v }
        const options = { maxChars: Math.round(Math.max(16, Math.min(200, num(maxField.text, 42)))), minSeconds: Math.max(0, Math.min(10, num(minField.text, 0))),
                          gapFrames: Math.round(Math.max(0, Math.min(60, num(gapField.text, 0)))), lines: linesBox.currentIndex === 1 ? 1 : 2,
                          singleWord: wordBox.checked, replace: replaceBox.checked && format === "",
                          format: format, stream: streamBox.visible ? streamBox.currentText : "",
                          style: styleBox.currentIndex > 0 ? (styleBox.styles[styleBox.currentIndex - 1] || {}).id || 0 : 0 }
        if (rangeBox.checked && pickedRange) {
            options.from = pickedRange.from
            options.to = pickedRange.to
        }
        prefs.set("captionsMaxChars", options.maxChars)
        prefs.set("captionsMinSeconds", options.minSeconds)
        prefs.set("captionsGapFrames", options.gapFrames)
        prefs.set("captionsLines", options.lines)
        prefs.set("captionsSingleWord", options.singleWord)
        const n = transcriber.createCaptionsWith(options)
        Ui.toast(n > 0 ? qsTr("Created %n caption(s).", "", n) : qsTr("The sequence has no transcript yet: Transcribe Sequence first."))
        close()
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { text: qsTr("Create"); primary: true; onClicked: dialog.apply() }
    ]
}
