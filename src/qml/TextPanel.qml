import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import A1Edit

// Premiere's Text panel, Captions tab: every caption on the sequence in
// time order, its text edited in place. Click a row to go to it; the row
// under the playhead is highlighted as it plays.
Item {
    id: panel
    property int editing: 0
    property alias styleEditor: styleEditor
    property alias transcribeDialog: transcribeDialog

    Connections {
        target: Ui
        function onCaptionEditRequested(id) {
            panel.tab = 1
            panel.editing = id
            const index = timeline.captions.findIndex(c => c.id === id)
            if (index >= 0)
                list.positionViewAtIndex(index, ListView.Contain)
        }
    }

    // Caption rows keyed on the caption's id: editing one caption updates
    // its own row, so the others keep their text field, caret and scroll
    // position. Hidden, the list only notes that it's behind and catches up
    // when shown.
    KeyedListModel { id: captionRows; keyProperty: "id" }
    property bool captionsStale: true
    function refreshCaptions() {
        if (!list.visible) {
            captionsStale = true
            return
        }
        captionsStale = false
        captionRows.values = timeline.captions
    }
    Connections { target: timeline; function onCaptionsChanged() { panel.refreshCaptions() } }
    // Graphics tab rows, keyed on "clip:layer": every text layer on the
    // sequence. Rebuilt after an edit only while the tab shows; hidden, it
    // only notes it's behind.
    KeyedListModel { id: graphicRows; keyProperty: "key" }
    property bool graphicsStale: true
    function refreshGraphics() {
        if (panel.tab !== 2 || !panel.visible) {
            graphicsStale = true
            return
        }
        graphicsStale = false
        graphicRows.values = timeline.graphicTexts()
    }
    Connections { target: timeline; function onHistoryChanged() { panel.refreshGraphics() } }
    onTabChanged: if (tab === 2 && graphicsStale) refreshGraphics()
    onVisibleChanged: if (visible && tab === 2 && graphicsStale) refreshGraphics()
    // Transcript lines keyed on their start frame: fixing a word or a new
    // pause updates the lines it touches instead of rebuilding the list.
    KeyedListModel { id: transcriptRows; keyProperty: "start"; values: transcriptView.shown }

    // A corrected transcript (.txt) that only fixes spelling, onto the
    // sequence's transcript or (mediaPath) one file's.
    function importCorrections(mediaPath) {
        win.chooseFile(false, qsTr("Import Corrected Transcript"), "", qsTr("Plain text"), ["*.txt"], (p) => {
            const n = transcriptTools.importCorrections(p, mediaPath)
            Ui.toast(n < 0 ? qsTr("Couldn't read %1").arg(p.split("/").pop()) : qsTr("Fixed %n word(s)", "", n))
        })
    }
    function exportTranscript(path, format) {
        Ui.toast(transcriptTools.exportTranscript(path, format) ? qsTr("Saved %1").arg(path.split("/").pop()) : qsTr("Couldn't save the transcript."))
    }
    // Premiere's Text panel tabs: Transcript, Captions, Graphics.
    property int tab: 1
    // The Transcript tab shows the sequence's transcript, or the Source
    // monitor clip's (source transcripts).
    property bool sourceMode: false
    // Delete in the Text panel: the transcript words picked, cut.
    function cutTranscriptSelection() { return tab === 0 && !sourceMode && transcriptView.cutSelection() }
    // Edit > Cut, Copy and Paste on transcript words: the clips under them
    // copied (and for Cut ripple-deleted), pasted before the picked word
    // or at the playhead, every track.
    readonly property bool transcriptPicked: tab === 0 && !sourceMode && transcriptView.selCount > 0
    function pickedWords() { return transcriptPicked ? { from: transcriptView.selFrom, to: transcriptView.selTo } : null }
    function copyTranscriptSelection() { return transcriptPicked && transcriptView.copySelection() }
    function cutTranscriptToClipboard() { return transcriptPicked && transcriptView.copySelection() && transcriptView.cutSelection() }
    function pasteTranscript() { return tab === 0 && !sourceMode && timeline.hasRangeClipboard && transcriptView.pasteHere() }
    SettingsTabs {
        id: tabs
        x: 8
        y: 4
        labels: [qsTr("Transcript"), qsTr("Captions"), qsTr("Graphics")]
        current: panel.tab
        onPicked: (index) => panel.tab = index
    }

    // ---- Transcript: the sequence's speech, from Transcribe Sequence ----
    ColumnLayout {
        anchors { fill: parent; topMargin: tabs.height + 8 }
        visible: live
        // The sequence transcript, or (sourceMode) the Source monitor's clip.
        readonly property bool live: panel.tab === 0 && !panel.sourceMode
        spacing: 0
        // Recomputed when a transcript arrives or the sequence changes.
        property int stamp: 0
        // Only edits that change what the transcript is made from (the
        // audible clips) re-run the transcript bindings, not every drag step.
        property int seenRevision: -1
        Connections {
            target: timeline
            function onChanged() {
                if (!transcriptView.visible)
                    return
                const r = transcriber.sequenceTranscriptRevision()
                if (r !== transcriptView.seenRevision) {
                    transcriptView.seenRevision = r
                    transcriptView.stamp++
                }
            }
        }
        onVisibleChanged: if (visible) stamp++
        Connections { target: transcriptTools; function onSpeakersChanged() { transcriptView.stamp++ } }
        id: transcriptView
        objectName: "transcriptView"
        readonly property var lines: { transcriptView.stamp; transcriber.revision; return transcriptView.live ? transcriber.sequenceTranscript() : [] }
        // Pauses at least this long show as […] where they fall.
        readonly property real pauseSeconds: prefs.transcriptPauseSeconds || 1
        readonly property var pauseList: { transcriptView.stamp; transcriber.revision; return transcriptView.live ? transcriber.pauses(pauseSeconds) : [] }
        readonly property var pauseEnds: { const m = {}; for (const p of pauseList) m[p.end] = p; return m }
        readonly property int fillerCount: lines.reduce((n, l) => n + (l.words || []).filter(w => w.filler).length, 0)
        // Earlier takes of a sentence said again: struck through, and
        // "takes" lists only the lines they're in.
        readonly property var takes: { transcriptView.stamp; transcriber.revision; return transcriptView.live && lines.length ? transcriptTools.repeatedTakes(0.6) : [] }
        function inTake(frame) { return takes.some(t => frame >= t.start && frame < t.end) }
        // Words whisper wasn't sure of: underlined, click to fix.
        readonly property real unsure: 0.5
        // Filter: "" all, "fillers" lines with filler words, "pauses" lines
        // after or with a pause.
        property string filter: ""
        function hasPause(line) {
            if (pauseEnds[line.start] !== undefined)
                return true
            return (line.words || []).some(w => pauseEnds[w.start] !== undefined)
        }
        // Censored words (Premiere 25.6): the list kept in Preferences,
        // where its words are said, and their word indexes for marking.
        readonly property var censorList: prefs.censoredWords || []
        readonly property var censorHits: { transcriptView.stamp; transcriber.revision; return transcriptView.live && censorList.length ? transcriptTools.censoredHits(censorList) : [] }
        readonly property var censorWords: { const m = {}; for (const h of censorHits) for (let i = h.from; i <= h.to; ++i) m[i] = true; return m }
        readonly property var censorStarts: { const m = {}; for (const h of censorHits) m[h.start] = true; return m }
        function censor(mode, hits) {
            const t = transcriptTools.censorTargets(hits)
            if (!t.ids || t.ids.length === 0) {
                Ui.toast(qsTr("No audio under those words"))
                return
            }
            const name = mode === "bleep" ? qsTr("Bleep Censored Words") : qsTr("Silence Censored Words")
            if (!clipOps.processAudioLater(t.ids, mode, { frameRanges: t.ranges, hz: 1000, level: -12 }, audioProcessDialog.folder(), name))
                Ui.toast(qsTr("Audio processing is busy; try again when it's done"))
        }
        function selectedHits() { return selCount > 0 && selTo < allWords.length ? [{ start: allWords[selFrom].start, end: allWords[selTo].end }] : [] }
        function setCensorList(list) { prefs.set("censoredWords", list.map(w => String(w).trim()).filter(w => w !== "")) }
        // Paper Edit (Premiere 26.5): stretches of the transcript picked one
        // after another, {start, end, text}, built into a new sequence.
        property bool paperEdit: false
        property var paperPicks: []
        readonly property int paperFrames: paperPicks.reduce((n, p) => n + p.end - p.start, 0)
        function addPaperPick() {
            if (selCount === 0 || selTo >= allWords.length)
                return
            const text = allWords.slice(selFrom, selTo + 1).map(w => w.text.trim()).join(" ")
            paperPicks = paperPicks.concat([{ start: allWords[selFrom].start, end: allWords[selTo].end, text: text }])
            selAnchor = selEnd = -1
        }
        // Preview plays the picks in order: the playhead jumps to the next
        // pick as it passes the end of one; any stop ends it.
        property int paperPreviewAt: -1
        function previewPaper() {
            if (paperPicks.length === 0)
                return
            paperPreviewAt = 0
            program.seek(paperPicks[0].start)
            program.play()
        }
        Connections {
            target: program
            enabled: transcriptView.paperPreviewAt >= 0
            function onPositionChanged() {
                const v = transcriptView, pick = v.paperPicks[v.paperPreviewAt]
                if (!pick || program.position < pick.end)
                    return
                if (v.paperPreviewAt + 1 >= v.paperPicks.length) {
                    v.paperPreviewAt = -1
                    program.pause()
                    return
                }
                v.paperPreviewAt++
                program.seek(v.paperPicks[v.paperPreviewAt].start)
            }
            function onPlayingChanged() { if (!program.playing) transcriptView.paperPreviewAt = -1 }
        }
        function createPaperSequence() {
            const id = timeline.sequenceFromRanges(paperPicks.map(p => [p.start, p.end]), "")
            if (id > 0)
                timeline.openSequence(id)
            return id
        }
        // Speaker filter: "" every speaker, else one speaker's key.
        property string speakerFilter: ""
        readonly property var speakerList: { transcriptView.stamp; transcriber.revision; return transcriptView.live ? transcriptTools.speakers() : [] }
        // Pre-normalize lowercase line text once per line load and hoist query (#103).
        readonly property var lowerLines: lines.map(l => String(l.text || "").toLowerCase())
        readonly property var shown: {
            const needle = search.text.toLowerCase()
            const hasNeedle = needle !== ""
            const spk = speakerFilter
            const flt = filter
            const lc = lowerLines
            const out = []
            for (let i = 0; i < lines.length; ++i) {
                const l = lines[i]
                if (hasNeedle && !lc[i].includes(needle))
                    continue
                if (spk !== "" && String(l.speaker || 1) !== spk)
                    continue
                if (flt !== "") {
                    const words = l.words || []
                    const ok = flt === "fillers" ? words.some(w => w.filler)
                             : flt === "censored" ? words.some(w => censorStarts[w.start] === true)
                             : flt === "takes" ? words.some(w => inTake(w.start)) : hasPause(l)
                    if (!ok)
                        continue
                }
                out.push(l)
            }
            return out
        }
        function fixWord(link) {
            const parts = link.split(":")
            const line = lines[parseInt(parts[1])]
            const word = line ? (line.words || [])[parseInt(parts[2])] : null
            if (!word)
                return
            const all = transcriptTools.words()
            const index = all.findIndex(w => w.start === word.start && w.text === word.text)
            prompt.ask(qsTr("Fix Word"), word.text.trim(), (text) => {
                if (text.trim() !== "" && index >= 0)
                    transcriptTools.fixWord(index, text.trim())
            })
        }
        // Text-based editing: words picked in the transcript (click, drag,
        // Shift+click), by their index in transcriptTools.words(); Delete
        // ripple-cuts them from the sequence.
        readonly property var allWords: { transcriptView.stamp; transcriber.revision; return transcriptView.live ? transcriptTools.words() : [] }
        // "line:k" (a line's k-th word) -> index in allWords.
        readonly property var wordIndex: {
            const map = {}, seen = {}
            for (let i = 0; i < allWords.length; ++i) {
                const w = allWords[i]
                const k = seen[w.line] || 0
                seen[w.line] = k + 1
                map[w.line + ":" + k] = i
            }
            return map
        }
        property int selAnchor: -1
        property int selEnd: -1
        readonly property int selFrom: Math.min(selAnchor, selEnd)
        readonly property int selTo: Math.max(selAnchor, selEnd)
        readonly property int selCount: selAnchor < 0 ? 0 : selTo - selFrom + 1
        onAllWordsChanged: { selAnchor = -1; selEnd = -1 }
        function pickWord(index, extend) {
            if (index < 0) {
                selAnchor = selEnd = -1
                return
            }
            if (!extend || selAnchor < 0)
                selAnchor = index
            selEnd = index
        }
        function copySelection() {
            if (selCount === 0 || selTo >= allWords.length)
                return false
            return timeline.copySequenceRanges([[allWords[selFrom].start, allWords[selTo].end]]) > 0
        }
        function pasteHere() {
            const at = selCount > 0 && selFrom < allWords.length ? allWords[selFrom].start : program.position
            selAnchor = selEnd = -1
            return timeline.pasteSequenceRanges(at)
        }
        function cutSelection() {
            if (selCount === 0)
                return false
            const from = selFrom, to = selTo
            selAnchor = selEnd = -1
            return transcriptTools.cutWords(from, to)
        }
        // Search scope: this sequence's lines, or every file's transcript.
        property bool searchMedia: false
        readonly property var mediaHits: { transcriber.revision; mediaPool.revision; return panel.visible && transcriptView.live && searchMedia && search.text.trim() !== ""
                                           ? transcriptTools.searchMedia(mediaQuery, mediaPool.paths()) : [] }
        // All Media searches every clip's transcript: once typing pauses.
        property string mediaQuery: ""
        Timer { id: mediaSearchDelay; interval: 250; onTriggered: transcriptView.mediaQuery = search.text }
        function openHit(hit) {
            session.loadSource(hit.path)
            Ui.activeMonitor = "source"
            Ui.activePanel = "source"
            Ui.showSourceTab()
            Qt.callLater(() => source.seek(Math.round(hit.start * (source.fps || 30))))
        }
        function escaped(text) { return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;") }
        // A line as rich text: filler words marked, pauses as […].
        // Each line's row in `lines`, made once per transcript (a findIndex
        // per rendered line, re-run on every word picked, before). The list
        // shown can be filtered, so its own index isn't this one.
        readonly property var lineRow: {
            const map = {}
            for (let i = 0; i < lines.length; ++i)
                map[lines[i].start + "|" + lines[i].text] = i
            return map
        }
        function richText(line) {
            const at = lineRow[line.start + "|" + line.text]
            const words = line.words || []
            if (words.length === 0)
                return escaped(line.text)
            const marked = filter === "fillers"
            const warn = String(Style.warning), bad = String(Style.danger)
            const pauseColor = filter === "pauses" ? warn : Style.textFaint
            const lineIndex = at !== undefined ? at : lines.findIndex(l => l.start === line.start && l.text === line.text)
            let out = ""
            for (let k = 0; k < words.length; ++k) {
                const w = words[k]
                if (pauseEnds[w.start] !== undefined)
                    out += "<font color='" + pauseColor + "'>[…]</font> "
                let text = w.filler ? "<font color='" + (marked ? warn : Style.textDim) + "'>" + (marked ? "<u>" : "") + escaped(w.text) + (marked ? "</u>" : "") + "</font>"
                                    : escaped(w.text)
                const global = wordIndex[lineIndex + ":" + k]
                if (global !== undefined && selCount > 0 && global >= selFrom && global <= selTo)
                    text = "<font color='" + Style.accentInk + "'><u>" + text + "</u></font>"
                if (w.p !== undefined && w.p < unsure)
                    text = "<a href='w:" + lineIndex + ":" + k + "'><font color='" + warn + "'>" + text + "</font></a>"
                else
                    text = "<a href='s:" + lineIndex + ":" + k + "'>" + text + "</a>"
                if (global !== undefined && censorWords[global])
                    text = "<font color='#e5484d'>" + (filter === "censored" ? "<u>" + text + "</u>" : text) + "</font>"
                if (takes.length && inTake(w.start))
                    text = "<s><font color='" + (filter === "takes" ? bad : Style.textDim) + "'>" + text + "</font></s>"
                out += text + " "
            }
            return out.trim()
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 6
            spacing: 6
            PTextField {
                id: search
                objectName: "transcriptSearch"
                Layout.fillWidth: true
                placeholderText: transcriptView.searchMedia ? qsTr("Search every clip's transcript") : qsTr("Search the transcript")
                onTextChanged: mediaSearchDelay.restart()
            }
            PComboBox {
                objectName: "transcriptSearchScope"
                Layout.preferredWidth: 130
                model: [qsTr("This Sequence"), qsTr("All Media")]
                currentIndex: transcriptView.searchMedia ? 1 : 0
                onActivated: (index) => transcriptView.searchMedia = index === 1
            }
            PComboBox {
                objectName: "transcriptOf"
                Layout.preferredWidth: 96
                model: [qsTr("Sequence"), qsTr("Source")]
                currentIndex: panel.sourceMode ? 1 : 0
                onActivated: (index) => panel.sourceMode = index === 1
            }
            PButton {
                objectName: "paperEditToggle"
                compact: true
                text: qsTr("Paper Edit")
                primary: transcriptView.paperEdit
                enabled: transcriptView.lines.length > 0
                onClicked: transcriptView.paperEdit = !transcriptView.paperEdit
            }
            PButton {
                objectName: "transcriptCut"
                visible: transcriptView.selCount > 0
                text: qsTr("Delete %n Word(s)", "", transcriptView.selCount)
                onClicked: transcriptView.cutSelection()
            }
            PButton {
                objectName: "transcribeSequence"
                text: transcriber.busy ? qsTr("Transcribing %1%").arg(Math.round(transcriber.progress * 100)) : qsTr("Transcribe")
                enabled: !transcriber.busy
                onClicked: transcribeDialog.openNew()
            }
            // What Transcribe covers: the sequence, In to Out, or the
            // selected clips' media.
            PComboBox {
                id: transcribeScope
                objectName: "transcribeScope"
                Layout.preferredWidth: 104
                model: [qsTr("Sequence"), qsTr("In to Out"), qsTr("Selected Clips")]
            }
            PButton { text: qsTr("Create Captions"); enabled: transcriptView.lines.length > 0; onClicked: { Ui.run("captions.fromTranscript"); panel.tab = 1 } }
            PButton { objectName: "alignScriptButton"; text: qsTr("Align Script…"); enabled: transcriptView.lines.length > 0; onClicked: Ui.run("captions.alignScript") }
            IconButton { objectName: "transcriptMore"; icon: "more"; tip: qsTr("More"); enabled: transcriptView.lines.length > 0; onClicked: transcriptMenu.popup(this, 0, height) }
        }
        // The transcript's ⋯ menu: export, replace a word, drop a speaker.
        PMenu {
            id: transcriptMenu
            objectName: "transcriptMenu"
            PMenuItem { text: qsTr("Export Transcript as Text…"); onTriggered: win.chooseFile(true, qsTr("Export Transcript"), timeline.activeName + " transcript.txt", qsTr("Plain text"), ["*.txt"], (p) => panel.exportTranscript(p, "txt")) }
            PMenuItem { text: qsTr("Export Transcript as CSV…"); onTriggered: win.chooseFile(true, qsTr("Export Transcript"), timeline.activeName + " transcript.csv", qsTr("Comma-separated values"), ["*.csv"], (p) => panel.exportTranscript(p, "csv")) }
            PMenuItem { text: qsTr("Export Transcript as SRT…"); onTriggered: win.chooseFile(true, qsTr("Export Transcript"), timeline.activeName + " transcript.srt", qsTr("SubRip"), ["*.srt"], (p) => panel.exportTranscript(p, "srt")) }
            PMenuItem { objectName: "importCorrections"; text: qsTr("Import Corrected Transcript…"); onTriggered: panel.importCorrections("") }
            PMenuSeparator {}
            PMenuItem {
                text: qsTr("Replace Word…")
                onTriggered: prompt.ask(qsTr("Word to replace"), search.text.trim(), (from) => {
                    if (from.trim() !== "")
                        prompt.ask(qsTr("Replace “%1” with").arg(from.trim()), from.trim(), (to) => Ui.toast(qsTr("Replaced %n word(s)", "", transcriptTools.replaceWords(from, to, false))))
                })
            }
            PMenu {
                title: qsTr("Censored Words")
                PMenuItem {
                    objectName: "censorEditList"
                    text: qsTr("Edit Word List…")
                    onTriggered: prompt.ask(qsTr("Censored words and phrases, separated by commas (end a word with * for every word it begins)"),
                                            transcriptView.censorList.join(", "), (text) => transcriptView.setCensorList(text.split(",")))
                }
                PMenuItem {
                    text: qsTr("Add Selected Words")
                    enabled: transcriptView.selCount > 0
                    onTriggered: {
                        const words = transcriptView.allWords.slice(transcriptView.selFrom, transcriptView.selTo + 1).map(w => w.text.trim()).join(" ")
                        transcriptView.setCensorList(transcriptView.censorList.concat([words]))
                    }
                }
                PMenuItem { text: qsTr("Import Word List…"); onTriggered: win.chooseFile(false, qsTr("Import Censored Words"), "", qsTr("Text files"), ["*.txt", "*.csv"], (p) => { const list = transcriptTools.importWordList(p); transcriptView.setCensorList(transcriptView.censorList.concat(list.filter(w => transcriptView.censorList.indexOf(w) < 0))); Ui.toast(qsTr("%n word(s) in the list", "", prefs.censoredWords.length)) }) }
                PMenuItem { text: qsTr("Export Word List…"); enabled: transcriptView.censorList.length > 0; onTriggered: win.chooseFile(true, qsTr("Export Censored Words"), "censored words.txt", qsTr("Plain text"), ["*.txt"], (p) => Ui.toast(transcriptTools.exportWordList(p, transcriptView.censorList) ? qsTr("Saved %1").arg(p.split("/").pop()) : qsTr("Couldn't save the list."))) }
                PMenuSeparator {}
                PMenuItem { objectName: "censorBleepAll"; text: qsTr("Bleep All Censored Words"); enabled: transcriptView.censorHits.length > 0; onTriggered: transcriptView.censor("bleep", transcriptView.censorHits) }
                PMenuItem { objectName: "censorSilenceAll"; text: qsTr("Silence All Censored Words"); enabled: transcriptView.censorHits.length > 0; onTriggered: transcriptView.censor("silence", transcriptView.censorHits) }
                PMenuItem { text: qsTr("Bleep Selected Words"); enabled: transcriptView.selCount > 0; onTriggered: transcriptView.censor("bleep", transcriptView.selectedHits()) }
                PMenuItem { text: qsTr("Silence Selected Words"); enabled: transcriptView.selCount > 0; onTriggered: transcriptView.censor("silence", transcriptView.selectedHits()) }
            }
            PMenu {
                title: qsTr("Delete All Dialogue of")
                enabled: transcriptView.speakerList.length > 1
                Repeater {
                    model: transcriptView.speakerList.length
                    PMenuItem {
                        required property int index
                        readonly property string key: transcriptView.speakerList[index] || ""
                        text: { transcriptView.stamp; return transcriptTools.speakerName(key) }
                        onTriggered: Ui.toast(qsTr("Deleted %n line(s)", "", transcriptTools.deleteSpeaker(key)))
                    }
                }
            }
        }
        // Text-based editing: filler words and pauses, found, shown and
        // deleted from the sequence in one go.
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            Layout.bottomMargin: 4
            visible: transcriptView.lines.length > 0
            spacing: 6
            PComboBox {
                objectName: "speakerFilter"
                visible: transcriptView.speakerList.length > 1
                Layout.preferredWidth: 120
                model: { transcriptView.stamp; return [qsTr("All Speakers")].concat(transcriptView.speakerList.map(k => transcriptTools.speakerName(k))) }
                currentIndex: transcriptView.speakerFilter === "" ? 0 : transcriptView.speakerList.indexOf(transcriptView.speakerFilter) + 1
                onActivated: (index) => transcriptView.speakerFilter = index === 0 ? "" : transcriptView.speakerList[index - 1]
            }
            PButton {
                objectName: "fillerFilter"
                compact: true
                text: qsTr("Filler Words (%1)").arg(transcriptView.fillerCount)
                primary: transcriptView.filter === "fillers"
                onClicked: transcriptView.filter = transcriptView.filter === "fillers" ? "" : "fillers"
            }
            PButton {
                objectName: "takesFilter"
                compact: true
                visible: transcriptView.takes.length > 0 || transcriptView.filter === "takes"
                text: qsTr("Repeated Takes (%1)").arg(transcriptView.takes.length)
                primary: transcriptView.filter === "takes"
                onClicked: transcriptView.filter = transcriptView.filter === "takes" ? "" : "takes"
            }
            PButton {
                objectName: "censorFilter"
                compact: true
                visible: transcriptView.censorList.length > 0
                text: qsTr("Censored (%1)").arg(transcriptView.censorHits.length)
                primary: transcriptView.filter === "censored"
                onClicked: transcriptView.filter = transcriptView.filter === "censored" ? "" : "censored"
            }
            PButton {
                objectName: "pauseFilter"
                compact: true
                text: qsTr("Pauses (%1)").arg(transcriptView.pauseList.length)
                primary: transcriptView.filter === "pauses"
                onClicked: transcriptView.filter = transcriptView.filter === "pauses" ? "" : "pauses"
            }
            Text { text: qsTr("longer than"); color: Style.textDim; font.pixelSize: Style.small }
            PTextField {
                objectName: "pauseSeconds"
                Layout.preferredWidth: 40
                text: String(transcriptView.pauseSeconds)
                horizontalAlignment: TextInput.AlignRight
                validator: DoubleValidator { bottom: 0.1; top: 60; decimals: 1 }
                onEditingFinished: prefs.set("transcriptPauseSeconds", Math.max(0.1, Math.min(60, parseFloat(text) || 1)))
            }
            Text { text: qsTr("s"); color: Style.textDim; font.pixelSize: Style.small }
            Item { Layout.fillWidth: true }
            PButton {
                objectName: "deleteFiltered"
                visible: transcriptView.filter !== "" && transcriptView.filter !== "censored"
                compact: true
                text: transcriptView.filter === "fillers" ? qsTr("Delete All Filler Words")
                    : transcriptView.filter === "takes" ? qsTr("Delete Earlier Takes") : qsTr("Delete All Pauses")
                enabled: transcriptView.filter === "fillers" ? transcriptView.fillerCount > 0
                    : transcriptView.filter === "takes" ? transcriptView.takes.length > 0 : transcriptView.pauseList.length > 0
                onClicked: {
                    if (transcriptView.filter === "takes") {
                        const r = agentBridge.run("transcript.removeTakes", {})
                        Ui.toast(r.ok ? qsTr("Deleted %n take(s)", "", r.result.removed || 0) : r.error)
                        return
                    }
                    const n = transcriptView.filter === "fillers" ? transcriber.deleteFillerWords()
                                                                  : transcriber.deletePauses(transcriptView.pauseSeconds)
                    Ui.toast(transcriptView.filter === "fillers" ? qsTr("Deleted %n filler word(s)", "", n) : qsTr("Deleted %n pause(s)", "", n))
                }
            }
        }
        // Silence remover: finds quiet stretches in the mix, shows them in
        // red on the timeline, then ripple-deletes them in one undo step.
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            Layout.bottomMargin: 4
            spacing: 6
            // Names and jargon whisper should spell right, saved with the project.
            PTextField {
                objectName: "transcriptVocabulary"
                Layout.preferredWidth: 150
                placeholderText: qsTr("Vocabulary: names, terms")
                text: project.settings.transcriptVocabulary || ""
                onEditingFinished: if (text !== (project.settings.transcriptVocabulary || "")) project.setSettings({ transcriptVocabulary: text })
            }
            Text { text: qsTr("Silence below"); color: Style.textDim; font.pixelSize: Style.small }
            PTextField {
                id: silenceDb
                objectName: "silenceDb"
                Layout.preferredWidth: 40
                // Kept in prefs, as the pause length is.
                text: prefs.transcriptSilenceDb !== undefined ? String(prefs.transcriptSilenceDb) : "-45"
                horizontalAlignment: TextInput.AlignRight
                validator: DoubleValidator { bottom: -90; top: 0; decimals: 0 }
                onEditingFinished: prefs.set("transcriptSilenceDb", Math.max(-90, Math.min(0, parseFloat(text) || -45)))
            }
            Text { text: qsTr("dB for"); color: Style.textDim; font.pixelSize: Style.small }
            PTextField {
                id: silenceSeconds
                objectName: "silenceSeconds"
                Layout.preferredWidth: 34
                text: prefs.transcriptSilenceSeconds !== undefined ? String(prefs.transcriptSilenceSeconds) : "0.5"
                horizontalAlignment: TextInput.AlignRight
                validator: DoubleValidator { bottom: 0.05; top: 60; decimals: 2 }
                onEditingFinished: prefs.set("transcriptSilenceSeconds", Math.max(0.05, Math.min(60, parseFloat(text) || 0.5)))
            }
            Text { text: qsTr("s"); color: Style.textDim; font.pixelSize: Style.small }
            // Measuring mixes the whole sequence's sound: it runs on a worker,
            // the button showing how far along it is (click to stop).
            PButton {
                objectName: "findSilences"
                compact: true
                readonly property bool busy: transcriptTools ? transcriptTools.silenceBusy : false
                text: busy ? qsTr("Stop (%1%)").arg(Math.round(transcriptTools.silenceProgress * 100)) : qsTr("Find Silences")
                enabled: busy || timeline.duration > 0
                onClicked: busy ? transcriptTools.cancelSilences()
                                : transcriptTools.findSilences(parseFloat(silenceDb.text) || -45, parseFloat(silenceSeconds.text) || 0.5, 0.1)
                Connections {
                    target: transcriptTools
                    function onSilencesFound(ranges) {
                        transcriptTools.setPreview(ranges, "silence")
                        if (ranges.length === 0)
                            Ui.toast(qsTr("No silences that long"))
                    }
                }
            }
            Item { Layout.fillWidth: true }
            PButton {
                objectName: "applyCutPreview"
                compact: true
                visible: (transcriptTools ? transcriptTools.previewRanges.length : 0) > 0
                text: qsTr("Delete %n Silence(s)", "", (transcriptTools ? transcriptTools.previewRanges.length : 0))
                onClicked: Ui.toast(qsTr("Deleted %n silence(s)", "", transcriptTools.applyPreview()))
            }
            IconButton {
                visible: (transcriptTools ? transcriptTools.previewRanges.length : 0) > 0
                icon: "close"
                iconSize: 10
                tip: qsTr("Clear Preview")
                onClicked: transcriptTools.clearPreview()
            }
        }
        // Paper Edit: the picks in order with their text and length, the
        // total, and Clear, Preview and Create Sequence.
        ColumnLayout {
            objectName: "paperEditPanel"
            visible: transcriptView.paperEdit
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            Layout.maximumHeight: 220
            spacing: 4
            RowLayout {
                Layout.fillWidth: true
                spacing: 6
                Text {
                    text: qsTr("Paper Edit: %n pick(s), %1", "", transcriptView.paperPicks.length).arg(timeline.timecode(transcriptView.paperFrames))
                    color: Style.text
                    font.pixelSize: Style.body
                    font.features: { "tnum": 1 }
                }
                Item { Layout.fillWidth: true }
                PButton { objectName: "paperAdd"; compact: true; text: qsTr("Add Selection"); enabled: transcriptView.selCount > 0; onClicked: transcriptView.addPaperPick() }
                PButton { objectName: "paperClear"; compact: true; text: qsTr("Clear"); enabled: transcriptView.paperPicks.length > 0; onClicked: { transcriptView.paperPicks = []; transcriptView.paperPreviewAt = -1 } }
                PButton {
                    objectName: "paperPreview"
                    compact: true
                    text: transcriptView.paperPreviewAt >= 0 ? qsTr("Stop") : qsTr("Preview")
                    enabled: transcriptView.paperPicks.length > 0
                    onClicked: transcriptView.paperPreviewAt >= 0 ? program.pause() : transcriptView.previewPaper()
                }
                PButton { objectName: "paperCreate"; compact: true; primary: true; text: qsTr("Create Sequence"); enabled: transcriptView.paperPicks.length > 0; onClicked: transcriptView.createPaperSequence() }
            }
            ListView {
                objectName: "paperPickList"
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, 180)
                clip: true
                model: transcriptView.paperPicks.length
                boundsBehavior: Flickable.StopAtBounds
                delegate: Rectangle {
                    id: pickRow
                    required property int index
                    readonly property var pick: transcriptView.paperPicks[index] || ({ start: 0, end: 0, text: "" })
                    width: ListView.view.width
                    height: pickText.contentHeight + 10
                    color: transcriptView.paperPreviewAt === index ? Style.wash(0.18) : index % 2 ? Style.panelAlt : "transparent"
                    Text {
                        x: 6; y: 5; width: 70
                        text: timeline.timecode(pickRow.pick.end - pickRow.pick.start)
                        color: Style.textDim
                        font.pixelSize: Style.small
                        font.features: { "tnum": 1 }
                    }
                    Text {
                        id: pickText
                        x: 80; y: 5
                        width: parent.width - x - 28
                        text: pickRow.pick.text
                        wrapMode: Text.Wrap
                        color: Style.text
                        font.pixelSize: Style.body
                    }
                    MouseArea { anchors.fill: parent; onClicked: program.seek(pickRow.pick.start) }
                    IconButton {
                        anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter }
                        icon: "close"; iconSize: 9
                        tip: qsTr("Remove from Paper Edit")
                        onClicked: transcriptView.paperPicks = transcriptView.paperPicks.filter((p, i) => i !== pickRow.index)
                    }
                }
            }
        }
        // All Media: the lines in every clip's transcript that match; click
        // one to open its clip in the Source monitor at that moment.
        ListView {
            id: mediaHitList
            objectName: "transcriptMediaHits"
            visible: transcriptView.searchMedia && search.text.trim() !== ""
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: transcriptView.mediaHits
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            delegate: Rectangle {
                required property var modelData
                width: ListView.view.width
                height: hitText.contentHeight + 30
                color: hitMouse.containsMouse ? Style.hover : "transparent"
                Text {
                    x: 10
                    y: 6
                    text: parent.modelData.path.split("/").pop() + "   " + timeline.timecode(Math.round(parent.modelData.start * timeline.fps))
                    color: Style.textDim
                    font.pixelSize: Style.small
                    font.features: { "tnum": 1 }
                }
                Text {
                    id: hitText
                    x: 10
                    y: 22
                    width: parent.width - 20
                    text: parent.modelData.text
                    wrapMode: Text.Wrap
                    color: Style.text
                    font.family: Style.font
                    font.pixelSize: Style.body + 1
                }
                MouseArea { id: hitMouse; anchors.fill: parent; hoverEnabled: true; onClicked: transcriptView.openHit(parent.modelData) }
            }
            Text {
                anchors.centerIn: parent
                visible: mediaHitList.count === 0
                text: qsTr("No transcript in the project says that.")
                color: Style.textFaint
                font.pixelSize: Style.body
            }
        }
        ListView {
            WheelScroller {}
            id: transcriptList
            visible: !mediaHitList.visible
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: transcriptRows
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            delegate: Rectangle {
                id: line
                required property var modelData
                required property int index
                readonly property bool live: program.position >= modelData.start && program.position < modelData.end
                width: ListView.view.width
                height: words.contentHeight + 30
                color: live ? Qt.alpha(Style.accent, 0.14) : "transparent"
                Text {
                    x: 10
                    y: 6
                    text: { transcriptView.stamp; return transcriptTools.speakerName(line.modelData.speaker || 1) + "   " + timeline.timecode(line.modelData.start) }
                    color: Style.textDim
                    // Click the name to rename the speaker everywhere.
                    MouseArea {
                        width: parent.width
                        height: parent.height
                        cursorShape: Qt.PointingHandCursor
                        onClicked: prompt.ask(qsTr("Rename Speaker"), transcriptTools.speakerName(line.modelData.speaker || 1),
                                              (text) => transcriptTools.renameSpeaker(line.modelData.speaker || 1, text.trim()))
                    }
                    font.pixelSize: Style.small
                    font.features: { "tnum": 1 }
                }
                Text {
                    id: words
                    x: 10
                    y: 22
                    width: parent.width - 20
                    text: transcriptView.richText(line.modelData)
                    textFormat: Text.StyledText
                    linkColor: color
                    wrapMode: Text.Wrap
                    color: line.live ? Style.strong : Style.text
                    // Click a word to go to it and pick it, drag or
                    // Shift+click to pick more; an unsure (amber) word
                    // clicked opens Fix Word.
                    MouseArea {
                        anchors.fill: parent
                        property bool dragged: false
                        function wordAt(x, y) {
                            const link = words.linkAt(x, y)
                            if (link === "")
                                return { link: "", index: -1 }
                            const parts = link.split(":")
                            const index = transcriptView.wordIndex[parts[1] + ":" + parts[2]]
                            return { link: link, index: index === undefined ? -1 : index }
                        }
                        onPressed: (mouse) => {
                            Ui.activePanel = "text"
                            dragged = false
                            const hit = wordAt(mouse.x, mouse.y)
                            if (hit.index < 0) {
                                transcriptView.pickWord(-1, false)
                                program.seek(line.modelData.start)
                                return
                            }
                            transcriptView.pickWord(hit.index, (mouse.modifiers & Qt.ShiftModifier) !== 0)
                        }
                        onPositionChanged: (mouse) => {
                            const hit = wordAt(mouse.x, mouse.y)
                            if (pressed && hit.index >= 0 && hit.index !== transcriptView.selEnd) {
                                dragged = true
                                transcriptView.pickWord(hit.index, true)
                            }
                        }
                        onClicked: (mouse) => {
                            const hit = wordAt(mouse.x, mouse.y)
                            if (hit.index < 0 || dragged || (mouse.modifiers & Qt.ShiftModifier))
                                return
                            const w = transcriptView.allWords[hit.index]
                            if (w)
                                program.seek(w.start)
                            if (hit.link.startsWith("w:"))
                                transcriptView.fixWord(hit.link)
                        }
                    }
                    font.family: Style.font
                    font.pixelSize: Style.body + 1
                }
                MouseArea { z: -1; anchors.fill: parent; onClicked: program.seek(line.modelData.start) }
            }
            Text {
                anchors.centerIn: parent
                visible: transcriptList.count === 0
                width: parent.width - 40
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: transcriber.busy ? qsTr("Transcribing %1…").arg(transcriber.current.split("/").pop())
                    : transcriber.engine === "" ? qsTr("Transcription runs on this computer with whisper. Install whisper.cpp (whisper-cli) or OpenAI Whisper, then press Transcribe.")
                    : search.text !== "" ? qsTr("Nothing matches.")
                    : transcriptView.filter === "fillers" ? qsTr("No filler words.")
                    : transcriptView.filter === "censored" ? qsTr("No censored words are said.")
                    : transcriptView.filter === "pauses" ? qsTr("No pauses that long.")
                    : transcriptView.filter === "takes" ? qsTr("No repeated takes.")
                    : qsTr("No transcript yet. Transcribe makes one from the sequence's audio.")
                color: Style.textFaint
                font.pixelSize: Style.body
            }
        }
    }

    // ---- Source transcript: the Source monitor clip's speech ----
    // Pick words to set the clip's In and Out, then Insert or Overwrite
    // them into the sequence, as Premiere's source transcripts do.
    ColumnLayout {
        id: sourceTranscript
        objectName: "sourceTranscript"
        anchors { fill: parent; topMargin: tabs.height + 8 }
        visible: panel.tab === 0 && panel.sourceMode
        spacing: 4
        readonly property string path: session.sourcePath
        readonly property bool has: { transcriber.revision; return visible && path !== "" && transcriber.hasTranscript(path) }
        readonly property var segments: { transcriber.revision; return has ? transcriber.transcriptOf(path) : [] }
        // Every word with its time (seconds) and its line: a segment's
        // words when the engine gave them, else the segment split evenly.
        readonly property var units: {
            const out = []
            for (let s = 0; s < segments.length; ++s) {
                const seg = segments[s]
                const words = (seg.words && seg.words.length) ? seg.words : null
                if (words) {
                    for (const w of words)
                        out.push({ text: String(w.text || w.word || "").trim(), start: w.start, end: w.end, line: s })
                } else {
                    const parts = String(seg.text || "").split(/\s+/).filter(t => t !== "")
                    const step = (seg.end - seg.start) / Math.max(1, parts.length)
                    for (let k = 0; k < parts.length; ++k)
                        out.push({ text: parts[k], start: seg.start + k * step, end: seg.start + (k + 1) * step, line: s })
                }
            }
            return out
        }
        readonly property var lineFirst: { const m = []; for (let i = units.length - 1; i >= 0; --i) m[units[i].line] = i; return m }
        property int anchorUnit: -1
        property int endUnit: -1
        readonly property int pickFrom: Math.min(anchorUnit, endUnit)
        readonly property int pickTo: Math.max(anchorUnit, endUnit)
        readonly property bool picked: anchorUnit >= 0 && pickTo < units.length
        onPathChanged: { anchorUnit = -1; endUnit = -1 }
        function pick(index, extend) {
            if (!extend || anchorUnit < 0)
                anchorUnit = index
            endUnit = index
            source.seek(Math.round(units[index].start * (source.fps || 30)))
        }
        function markPicked() {
            if (!picked)
                return false
            const fps = source.fps || 30
            session.setSourceRangeFrames(Math.floor(units[pickFrom].start * fps), Math.max(Math.floor(units[pickFrom].start * fps), Math.ceil(units[pickTo].end * fps) - 1))
            return true
        }
        function richLine(s) {
            let out = ""
            for (let i = lineFirst[s] === undefined ? units.length : lineFirst[s]; i < units.length && units[i].line === s; ++i) {
                const u = units[i]
                const text = u.text.replace(/&/g, "&amp;").replace(/</g, "&lt;")
                const on = picked && i >= pickFrom && i <= pickTo
                out += "<a href='" + i + "'>" + (on ? "<font color='" + Style.accentInk + "'><u>" + text + "</u></font>" : text) + "</a> "
            }
            return out.trim()
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 6
            spacing: 6
            PComboBox {
                objectName: "transcriptOfSource"
                Layout.preferredWidth: 96
                model: [qsTr("Sequence"), qsTr("Source")]
                currentIndex: panel.sourceMode ? 1 : 0
                onActivated: (index) => panel.sourceMode = index === 1
            }
            Text {
                Layout.fillWidth: true
                elide: Text.ElideMiddle
                text: sourceTranscript.path === "" ? qsTr("Open a clip in the Source monitor") : session.sourceName
                color: Style.textDim
                font.pixelSize: Style.body
            }
            PButton {
                objectName: "sourceTranscribe"
                visible: sourceTranscript.path !== "" && !sourceTranscript.has
                text: transcriber.busy ? qsTr("Transcribing %1%").arg(Math.round(transcriber.progress * 100)) : qsTr("Transcribe")
                enabled: !transcriber.busy
                onClicked: transcriber.transcribe([sourceTranscript.path])
            }
            PButton { objectName: "sourceImportCorrections"; compact: true; visible: sourceTranscript.has; text: qsTr("Import Corrections…"); onClicked: panel.importCorrections(sourceTranscript.path) }
            PButton { objectName: "sourceMarkPicked"; compact: true; text: qsTr("Set In/Out"); enabled: sourceTranscript.picked; onClicked: sourceTranscript.markPicked() }
            PButton { objectName: "sourceInsertPicked"; compact: true; text: qsTr("Insert"); enabled: sourceTranscript.picked; onClicked: if (sourceTranscript.markPicked()) session.editSource(false) }
            PButton { objectName: "sourceOverwritePicked"; compact: true; text: qsTr("Overwrite"); enabled: sourceTranscript.picked; onClicked: if (sourceTranscript.markPicked()) session.editSource(true) }
        }
        ListView {
            WheelScroller {}
            objectName: "sourceTranscriptList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: sourceTranscript.segments.length
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            delegate: Item {
                id: segRow
                required property int index
                readonly property var seg: sourceTranscript.segments[index] || ({ start: 0, text: "" })
                width: ListView.view.width
                height: segText.contentHeight + 14
                Text {
                    x: 8; y: 7; width: 70
                    text: timeline.timecode(Math.round(segRow.seg.start * timeline.fps))
                    color: Style.textDim
                    font.pixelSize: Style.small
                    font.features: { "tnum": 1 }
                }
                Text {
                    id: segText
                    x: 84; y: 6
                    width: parent.width - x - 10
                    textFormat: Text.RichText
                    text: { sourceTranscript.anchorUnit; sourceTranscript.endUnit; return sourceTranscript.richLine(segRow.index) }
                    wrapMode: Text.Wrap
                    color: Style.text
                    linkColor: Style.text
                    font.family: Style.font
                    font.pixelSize: Style.body + 1
                    property bool shift: false
                    onLinkActivated: (link) => sourceTranscript.pick(parseInt(link), shiftArea.shift)
                    MouseArea {
                        id: shiftArea
                        property bool shift: false
                        anchors.fill: parent
                        acceptedButtons: Qt.LeftButton
                        cursorShape: segText.linkAt(mouseX, mouseY) !== "" ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onPressed: (mouse) => { shift = (mouse.modifiers & Qt.ShiftModifier) !== 0; mouse.accepted = false }
                    }
                }
            }
            Text {
                anchors.centerIn: parent
                visible: sourceTranscript.segments.length === 0
                width: parent.width - 40
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: sourceTranscript.path === "" ? qsTr("Open a clip in the Source monitor to read its transcript.")
                    : qsTr("This clip has no transcript yet. Transcribe it here or from the Project panel.")
                color: Style.textFaint
                font.pixelSize: Style.body
            }
        }
    }

    ColumnLayout {
        anchors { fill: parent; topMargin: tabs.height + 8 }
        visible: panel.tab === 1
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 6
            spacing: 4
            Text {
                Layout.fillWidth: true
                text: qsTr("Captions  ·  %n caption(s)", "", timeline.captions.length)
                color: Style.textDim
                font.pixelSize: Style.small
            }
            PCheckBox {
                text: qsTr("Show")
                checked: timeline.showCaptions
                onToggled: timeline.showCaptions = checked
            }
            IconButton { icon: "import"; tip: qsTr("Import Captions (SRT)"); onClicked: Ui.run("captions.import") }
            IconButton { icon: "exportArrow"; tip: qsTr("Export Captions (SRT)"); enabled: timeline.captions.length > 0; onClicked: Ui.run("captions.export") }
            IconButton { icon: "plus"; tip: qsTr("Add Caption at the Playhead"); onClicked: Ui.run("captions.add") }
            IconButton {
                objectName: "captionFindToggle"
                icon: "search"; tip: qsTr("Find and Replace")
                checked: findBar.visible
                onClicked: { findBar.visible = !findBar.visible; if (findBar.visible) findField.forceActiveFocus() }
            }
            IconButton { objectName: "captionsMore"; icon: "more"; tip: qsTr("More"); onClicked: captionMenu.popup(this, 0, height) }
        }
        // Premiere's Captions menu: split, merge, shift, export as text.
        PMenu {
            id: captionMenu
            objectName: "captionMenu"
            PMenuItem { command: "captions.split" }
            PMenuItem { command: "captions.merge" }
            PMenuItem { command: "captions.shift" }
            PMenuSeparator {}
            PMenuItem { command: "captions.export" }
            PMenuItem { command: "captions.exportTxt" }
            PMenuItem { command: "captions.exportCsv" }
        }
        // Find and Replace in the active track's captions.
        RowLayout {
            id: findBar
            objectName: "captionFindBar"
            visible: false
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            spacing: 4
            readonly property int matches: { timeline.historyIndex; return visible ? timeline.countInCaptions(findField.text, matchCase.checked, wholeWord.checked) : 0 }
            // Next and Previous: the caption with a match after (or before)
            // the one picked, picked and shown at the playhead.
            function step(dir) {
                const needle = findField.text
                if (needle === "")
                    return
                const all = captionRows.values || []
                const esc = needle.replace(/[.*+?^${}()|[\]\\]/g, "\\$&")
                const re = new RegExp(wholeWord.checked ? "\\b" + esc + "\\b" : esc, matchCase.checked ? "" : "i")
                const from = all.findIndex(c => c.id === Ui.selectedCaption)
                for (let n = 1; n <= all.length; ++n) {
                    const i = ((from < 0 ? (dir > 0 ? -1 : 0) : from) + dir * n + all.length * 2) % all.length
                    if (re.test(all[i].text || "")) {
                        Ui.selectedCaption = all[i].id
                        Ui.pickedCaptions = []
                        program.seek(all[i].start)
                        list.positionViewAtIndex(i, ListView.Contain)
                        return
                    }
                }
            }
            PTextField {
                id: findField; objectName: "captionFind"; Layout.fillWidth: true; placeholderText: qsTr("Find")
                // Enter finds the next match (Shift+Enter the one before),
                // Escape closes the bar.
                Keys.onReturnPressed: (event) => findBar.step((event.modifiers & Qt.ShiftModifier) ? -1 : 1)
                onEscaped: findBar.visible = false
            }
            IconButton { icon: "chevronLeft"; iconSize: 12; tip: qsTr("Previous Match"); enabled: findBar.matches > 0; onClicked: findBar.step(-1) }
            IconButton { icon: "chevronRight"; iconSize: 12; tip: qsTr("Next Match"); enabled: findBar.matches > 0; onClicked: findBar.step(1) }
            PTextField { id: replaceField; objectName: "captionReplace"; Layout.fillWidth: true; placeholderText: qsTr("Replace") }
            PCheckBox { id: matchCase; text: qsTr("Match case") }
            PCheckBox { id: wholeWord; text: qsTr("Whole word") }
            Text { text: findField.text === "" ? "" : qsTr("%n match(es)", "", findBar.matches); color: Style.textDim; font.pixelSize: Style.small }
            PButton {
                objectName: "captionReplaceAll"
                text: qsTr("Replace All")
                enabled: findBar.matches > 0
                onClicked: Ui.toast(qsTr("Replaced %n time(s)", "", timeline.replaceInCaptions(findField.text, replaceField.text, matchCase.checked, wholeWord.checked)))
            }
        }
        CaptionStylePanel { id: styleEditor; Layout.fillWidth: true; Layout.bottomMargin: 4 }
        ListView {
            WheelScroller {}
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: captionRows
            onVisibleChanged: if (visible && panel.captionsStale) panel.refreshCaptions()
            // While playing, the caption under the playhead stays in view
            // (found by halving: the captions are in time order).
            property int liveIndex: -1
            Connections {
                target: program
                enabled: list.visible && program.playing
                function onPositionChanged() {
                    const all = captionRows.values || []
                    const at = program.position
                    let lo = 0, hi = all.length - 1, found = -1
                    while (lo <= hi) {
                        const mid = (lo + hi) >> 1
                        if (all[mid].start <= at) { found = mid; lo = mid + 1 } else hi = mid - 1
                    }
                    if (found >= 0 && at >= all[found].start + all[found].duration)
                        found = -1
                    if (found >= 0 && found !== list.liveIndex) {
                        list.liveIndex = found
                        list.positionViewAtIndex(found, ListView.Contain)
                    }
                }
            }
            Component.onCompleted: panel.refreshCaptions()
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            delegate: Rectangle {
                id: row
                required property var modelData
                required property int index
                readonly property bool live: program.position >= modelData.start && program.position < modelData.start + modelData.duration
                width: ListView.view.width
                height: Math.max(44, field.contentHeight + 26)
                color: Ui.selectedCaption === modelData.id || Ui.pickedCaptions.indexOf(modelData.id) >= 0 ? Style.selection : live ? Qt.alpha(Style.accent, 0.12) : index % 2 ? Style.panelAlt : "transparent"
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
                Column {
                    x: 8
                    y: 6
                    spacing: 2
                    Text { text: row.modelData.timecode; color: Style.textDim; font.pixelSize: Style.small; font.features: { "tnum": 1 } }
                    Text { text: row.modelData.endTimecode; color: Style.textFaint; font.pixelSize: Style.small; font.features: { "tnum": 1 } }
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: (mouse) => {
                        const id = row.modelData.id
                        // Shift picks the run from the last pick, Ctrl adds or takes one.
                        if ((mouse.modifiers & Qt.ShiftModifier) && Ui.selectedCaption > 0) {
                            const all = timeline.captions
                            const a = all.findIndex(c => c.id === Ui.selectedCaption), b = row.index
                            if (a >= 0)
                                Ui.pickedCaptions = all.slice(Math.min(a, b), Math.max(a, b) + 1).map(c => c.id)
                            return
                        }
                        if (mouse.modifiers & Qt.ControlModifier) {
                            const list = Ui.pickedCaptions
                            Ui.pickedCaptions = list.indexOf(id) >= 0 ? list.filter(x => x !== id) : list.concat([id])
                            Ui.selectedCaption = id
                            return
                        }
                        Ui.pickedCaptions = [id]
                        Ui.selectedCaption = id
                        program.seek(row.modelData.start)
                    }
                }
                TextArea {
                    id: field
                    objectName: "captionText"
                    // The app's own context menu, not Qt's default (Ui.openTextMenu).
                    ContextMenu.menu: null
                    ContextMenu.onRequested: (position) => Ui.openTextMenu(field, position)
                    x: 96
                    y: 4
                    width: parent.width - x - 34
                    height: parent.height - 8
                    text: row.modelData.text
                    Connections { target: row; function onModelDataChanged() { if (!field.activeFocus) field.text = row.modelData.text } }
                    wrapMode: TextEdit.Wrap
                    color: Style.text
                    selectionColor: Style.selection
                    selectedTextColor: Style.text
                    font.family: Style.font
                    font.pixelSize: Style.body
                    background: Rectangle {
                        color: field.activeFocus ? Style.field : "transparent"
                        border.color: field.activeFocus ? Style.focus : "transparent"
                        radius: Style.radius
                    }
                    Component.onCompleted: if (panel.editing === row.modelData.id) { forceActiveFocus(); selectAll() }
                    onActiveFocusChanged: {
                        if (activeFocus) {
                            Ui.selectedCaption = row.modelData.id
                            program.seek(row.modelData.start)
                        } else if (text !== row.modelData.text) {
                            timeline.setCaption(row.modelData.id, row.modelData.start, row.modelData.duration, text)
                        }
                    }
                    // Ctrl/Cmd+Z undoes the typing while there's typing to undo
                    // (it isn't an edit until the field lets go); with none, it
                    // goes on to the app's Undo.
                    Keys.onShortcutOverride: (event) => {
                        if (event.key === Qt.Key_Z && (event.modifiers & Qt.ControlModifier))
                            event.accepted = (event.modifiers & Qt.ShiftModifier) ? canRedo : (canUndo || text !== row.modelData.text)
                        else if (!(event.modifiers & Qt.ControlModifier))
                            event.accepted = true
                    }
                    Keys.onEscapePressed: focus = false
                    Connections {
                        target: panel
                        function onEditingChanged() {
                            if (panel.editing === row.modelData.id) {
                                field.forceActiveFocus()
                                field.selectAll()
                            }
                        }
                    }
                }
                IconButton {
                    anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
                    icon: "trash"
                    iconSize: 11
                    tip: qsTr("Delete Caption")
                    onClicked: timeline.removeCaption(row.modelData.id)
                }
            }
            Text {
                anchors.centerIn: parent
                visible: list.count === 0
                width: parent.width - 40
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: qsTr("No captions yet. Add one at the playhead (+), or import a caption file (.srt, .vtt, .scc, .mcc, .stl or .xml).")
                color: Style.textFaint
                font.pixelSize: Style.body
            }
        }
    }

    // ---- Graphics: every text layer of the sequence, edited in place ----
    ColumnLayout {
        objectName: "graphicsTab"
        anchors { fill: parent; topMargin: tabs.height + 8 }
        visible: panel.tab === 2
        spacing: 4
        RowLayout {
            id: graphicsFind
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            spacing: 4
            readonly property int matches: { timeline.historyIndex; return panel.tab === 2 && graphicsFindField.text !== "" ? timeline.countInGraphics(graphicsFindField.text, graphicsCase.checked, graphicsWhole.checked) : 0 }
            PTextField { id: graphicsFindField; objectName: "graphicsFind"; Layout.fillWidth: true; placeholderText: qsTr("Find"); onEscaped: graphicsFind.visible = false }
            PTextField { id: graphicsReplaceField; objectName: "graphicsReplace"; Layout.fillWidth: true; placeholderText: qsTr("Replace") }
            PCheckBox { id: graphicsCase; text: qsTr("Match case") }
            PCheckBox { id: graphicsWhole; text: qsTr("Whole word") }
            Text { text: graphicsFindField.text === "" ? "" : qsTr("%n match(es)", "", graphicsFind.matches); color: Style.textDim; font.pixelSize: Style.small }
            PButton {
                objectName: "graphicsReplaceAll"
                text: qsTr("Replace All")
                enabled: graphicsFind.matches > 0
                onClicked: Ui.toast(qsTr("Replaced %n time(s)", "", timeline.replaceInGraphics(graphicsFindField.text, graphicsReplaceField.text, graphicsCase.checked, graphicsWhole.checked)))
            }
        }
        ListView {
            WheelScroller {}
            id: graphicsList
            objectName: "graphicsList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: graphicRows
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            delegate: Rectangle {
                id: grow
                required property var modelData
                required property int index
                width: ListView.view.width
                height: Math.max(44, gfield.contentHeight + 26)
                color: timeline.selection.length === 1 && timeline.selection[0] === modelData.id ? Style.selection : index % 2 ? Style.panelAlt : "transparent"
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
                Column {
                    x: 8
                    y: 6
                    width: 84
                    spacing: 2
                    Text { text: grow.modelData.timecode; color: Style.textDim; font.pixelSize: Style.small; font.features: { "tnum": 1 } }
                    Text { width: parent.width; elide: Text.ElideRight; text: qsTr("V%1 · %2").arg(grow.modelData.track + 1).arg(grow.modelData.clipName); color: Style.textFaint; font.pixelSize: Style.small }
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: { timeline.selectIds([grow.modelData.id]); program.seek(grow.modelData.start) }
                }
                TextArea {
                    id: gfield
                    // The app's own context menu, not Qt's default (Ui.openTextMenu).
                    ContextMenu.menu: null
                    ContextMenu.onRequested: (position) => Ui.openTextMenu(gfield, position)
                    objectName: "graphicText"
                    x: 96
                    y: 4
                    width: parent.width - x - 8
                    height: parent.height - 8
                    text: grow.modelData.text
                    // Typing breaks the binding; a Replace All or an undo
                    // still shows here.
                    Connections { target: grow; function onModelDataChanged() { if (!gfield.activeFocus) gfield.text = grow.modelData.text } }
                    wrapMode: TextEdit.Wrap
                    color: Style.text
                    selectionColor: Style.selection
                    selectedTextColor: Style.text
                    font.family: Style.font
                    font.pixelSize: Style.body
                    background: Rectangle {
                        color: gfield.activeFocus ? Style.field : "transparent"
                        border.color: gfield.activeFocus ? Style.focus : "transparent"
                        radius: Style.radius
                    }
                    onActiveFocusChanged: {
                        if (activeFocus) {
                            timeline.selectIds([grow.modelData.id])
                            program.seek(grow.modelData.start)
                        } else if (text !== grow.modelData.text) {
                            timeline.setString(grow.modelData.id, grow.modelData.index, "text", text)
                        }
                    }
                    // Ctrl/Cmd+Z undoes the typing while there's typing to undo
                    // (it isn't an edit until the field lets go); with none, it
                    // goes on to the app's Undo.
                    Keys.onShortcutOverride: (event) => {
                        if (event.key === Qt.Key_Z && (event.modifiers & Qt.ControlModifier))
                            event.accepted = (event.modifiers & Qt.ShiftModifier) ? canRedo : (canUndo || text !== grow.modelData.text)
                        else if (!(event.modifiers & Qt.ControlModifier))
                            event.accepted = true
                    }
                    Keys.onEscapePressed: focus = false
                }
            }
            Text {
                anchors.centerIn: parent
                visible: graphicsList.count === 0
                width: parent.width - 40
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: qsTr("No text in this sequence's graphics yet. Add a title with the Type tool.")
                color: Style.textFaint
                font.pixelSize: Style.body
            }
        }
    }

    // Transcribe: Premiere's dialog, for this run only: language, whether
    // to separate speakers, and which audio channel (or a mix of all).
    PDialog {
        id: transcribeDialog
        objectName: "transcribeDialog"
        title: qsTr("Transcribe")
        width: 400
        readonly property var languages: ["auto", "en", "es", "fr", "de", "it", "pt", "nl", "ru", "ja", "ko", "zh", "hi", "ar", "tr", "pl", "sv"]
        readonly property var languageNames: [qsTr("Detect automatically"), qsTr("English"), qsTr("Spanish"), qsTr("French"), qsTr("German"), qsTr("Italian"),
            qsTr("Portuguese"), qsTr("Dutch"), qsTr("Russian"), qsTr("Japanese"), qsTr("Korean"), qsTr("Chinese"), qsTr("Hindi"), qsTr("Arabic"),
            qsTr("Turkish"), qsTr("Polish"), qsTr("Swedish")]
        function openNew() {
            const lang = prefs.transcribeAutoLanguage ? "auto" : (prefs.transcribeLanguage || "en")
            languageBox.currentIndex = Math.max(0, languages.indexOf(lang))
            speakersBox.checked = prefs.transcribeSpeakers === "auto"
            channelBox.currentIndex = 0
            dialogScope.currentIndex = transcribeScope.currentIndex
            open()
        }
        function options() {
            return { language: languages[languageBox.currentIndex], speakers: speakersBox.checked, channel: channelBox.currentIndex }
        }
        function run() {
            const scope = ["sequence", "inout", "selection"][dialogScope.currentIndex]
            transcribeScope.currentIndex = dialogScope.currentIndex
            const n = transcriptTools.transcribeScope(scope, 0, options())
            Ui.toast(transcriber.engine === "" ? qsTr("Install whisper.cpp or OpenAI Whisper to transcribe (Preferences > Media Analysis & Transcription).")
                     : n > 0 ? qsTr("Transcribing %n file(s)…", "", n) : qsTr("Nothing new to transcribe there"))
            close()
        }
        GridLayout {
            width: parent.width
            columns: 2
            rowSpacing: 10
            columnSpacing: 10
            Text { text: qsTr("Transcribe:"); color: Style.text; font.pixelSize: Style.body }
            PComboBox { id: dialogScope; objectName: "transcribeDialogScope"; Layout.fillWidth: true; model: [qsTr("The sequence"), qsTr("In to Out"), qsTr("Selected clips")] }
            Text { text: qsTr("Language:"); color: Style.text; font.pixelSize: Style.body }
            PComboBox { id: languageBox; objectName: "transcribeLanguage"; Layout.fillWidth: true; model: transcribeDialog.languageNames }
            Text { text: qsTr("Audio channel:"); color: Style.text; font.pixelSize: Style.body }
            PComboBox {
                id: channelBox
                objectName: "transcribeChannel"
                Layout.fillWidth: true
                model: [qsTr("Mix of all channels"), qsTr("Channel 1"), qsTr("Channel 2"), qsTr("Channel 3"), qsTr("Channel 4"),
                        qsTr("Channel 5"), qsTr("Channel 6"), qsTr("Channel 7"), qsTr("Channel 8")]
            }
            PCheckBox { id: speakersBox; objectName: "transcribeSpeakers"; text: qsTr("Separate speakers"); Layout.columnSpan: 2 }
        }
        buttons: [
            PButton { text: qsTr("Cancel"); onClicked: transcribeDialog.close() },
            PButton { objectName: "transcribeRun"; text: qsTr("Transcribe"); primary: true; onClicked: transcribeDialog.run() }
        ]
    }
}
