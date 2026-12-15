import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
Item {
    id: panel
    property string filter: ""
    property var openFolders: ({"Video Effects": true, "Video Transitions": true, "Audio Effects": true, "Audio Transitions": true, "Color Studio Presets": false})
    readonly property var catalog: { timeline.pluginRevision; const off = Array.from(prefs.audioDisabledEffects || []); return timeline.effectCatalog().filter(e => e.video !== false || e.transition || !off.includes(e.type)).concat(processEntries) }
    readonly property var processFolders: ({
        normalize: "Amplitude and Compression", loudness: "Amplitude and Compression", amplify: "Amplitude and Compression",
        fadeIn: "Amplitude and Compression", fadeOut: "Amplitude and Compression", studioFadeOut: "Amplitude and Compression",
        adjustableFade: "Amplitude and Compression", gainEnvelope: "Amplitude and Compression", fadeEnvelope: "Amplitude and Compression",
        matchEq: "Filter and EQ", spectralEdit: "Filter and EQ", reverseReverb: "Reverb",
        truncateSilence: "Diagnostics", clipFix: "Diagnostics", repair: "Diagnostics", dropouts: "Diagnostics",
        spectralRepair: "Noise Reduction/Restoration", wowFlutter: "Noise Reduction/Restoration", soundRemover: "Noise Reduction/Restoration",
        changeSpeed: "Time and Pitch", changeTempo: "Time and Pitch", changePitch: "Time and Pitch", paulstretch: "Time and Pitch",
        pitchBend: "Time and Pitch", pitchCurve: "Time and Pitch" })
    readonly property var processAliases: ({
        normalize: ["Normalize (process)", "Peak"], loudness: ["Match Loudness", "LUFS", "Loudness"], amplify: ["Gain", "Volume"],
        truncateSilence: ["Delete Silence", "Remove Silence"], clipFix: ["DeClipper", "Declip"], repair: ["Auto Heal", "Heal"],
        dropouts: ["Auto Heal"], sounds: ["Mark Audio", "Sound Finder"], silences: ["Mark Audio"], stats: ["Measure RMS", "Amplitude Statistics"],
        clipping: ["Find Clipping", "Clip Detection"], spectrum: ["Frequency Analysis"], changeTempo: ["Stretch and Pitch", "Sliding Stretch", "Time Stretch"],
        changePitch: ["Stretch and Pitch", "Pitch Shift"], changeSpeed: ["Stretch and Pitch"], spectralRepair: ["Spectral Delete", "Spectral Edit"],
        soundRemover: ["Sound Remover (process)", "Noise Print"], silence: ["Mute", "Insert Silence"], tone: ["Tones", "Sine"],
        gainEnvelope: ["Gain Envelope (process)", "Volume Envelope"], fadeEnvelope: ["Fade Envelope (process)"],
        pitchBend: ["Pitch Bender (process)"], pitchCurve: ["Manual Pitch Correction (process)"], speech: ["Text to Speech", "Generate Speech", "TTS"],
        mono: ["Convert to Mono"], reverse: ["Backwards"], removeDc: ["DC Bias", "Repair DC Offset"] })
    readonly property var processEntries: {
        const out = []
        const dialog = typeof audioProcessDialog !== "undefined" ? audioProcessDialog : null
        if (!dialog) return out
        const tags = { process: qsTr("process"), analyze: qsTr("analyze"), generate: qsTr("generate") }
        for (const mode of ["process", "analyze", "generate"])
            for (const entry of dialog.catalog[mode] || []) {
                const folder = mode === "generate" ? "Generate" : mode === "analyze" ? "Diagnostics" : processFolders[entry.op] || "Special"
                const name = String(entry.name).replace(/ \(.*\)$/, "")
                out.push({ type: "process:" + mode + ":" + entry.op, name: name + " (" + tags[mode] + ")", category: "Audio Effects/" + folder,
                           video: false, transition: false, process: true, mode: mode, op: entry.op, aliases: processAliases[entry.op] || [] })
            }
        return out
    }
    property var picked: null
    function identity(e) {
        if (!e) return ""
        if (e.custom && e.folder) return "bin:" + e.bin
        return [e.custom ? "c" + e.bin : "", e.folder ? "f" : "i", e.key !== undefined ? e.key : (e.type || "") + "|" + (e.path || "") + "|" + (e.name || "")].join("/")
    }
    function isDefault(item) { return item.type === (item.video ? prefs.transitionVideoDefault : prefs.transitionAudioDefault) }
    PMenu {
        id: presetMenu
        PMenuItem {
            text: panel.picked && panel.picked.preset ? qsTr("Export Preset…") : qsTr("Export All Presets…")
            onTriggered: win.exportPresets(panel.picked && panel.picked.preset ? [panel.picked.path] : [])
        }
        PMenuItem { text: qsTr("Import Presets…"); onTriggered: Ui.run("effects.importPremiere") }
        PMenuItem {
            objectName: "presetPropertiesItem"; visible: !!panel.picked && panel.picked.preset === true && !panel.picked.path.startsWith("builtin:")
            height: visible ? implicitHeight : 0; text: qsTr("Preset Properties…")
            onTriggered: win.presetProperties(panel.picked.path)
        }
        PMenuItem {
            visible: !!panel.picked && panel.picked.preset === true && !panel.picked.path.startsWith("builtin:"); height: visible ? implicitHeight : 0
            text: qsTr("Delete Preset")
            onTriggered: {
                const path = panel.picked.path
                confirm.ask(qsTr("Delete Preset?"), qsTr("\"%1\" will be deleted. This can't be undone.").arg(panel.picked.name || path.split("/").pop()),
                            qsTr("Delete"), () => library.deletePreset(path))
            }
        }
    }
    PMenu {
        id: customMenu
        PMenuItem {
            visible: !!panel.picked && panel.picked.folder === true; height: visible ? implicitHeight : 0; text: qsTr("Rename")
            onTriggered: { const item = panel.picked; prompt.ask(qsTr("Rename Custom Bin"), item.name, (text) => library.renameCustomBin(item.bin, text)) }
        }
        PMenuItem { text: panel.picked && panel.picked.folder ? qsTr("Delete Custom Bin") : qsTr("Remove from Bin"); onTriggered: panel.deletePicked() }
    }
    PMenu {
        id: transitionMenu; objectName: "transitionMenu"
        PMenuItem {
            objectName: "setDefaultTransition"; text: qsTr("Set Selected as Default Transition"); enabled: !!panel.picked && !panel.isDefault(panel.picked)
            onTriggered: prefs.set(panel.picked.video ? "transitionVideoDefault" : "transitionAudioDefault", panel.picked.type)
        }
        PMenuItem { text: qsTr("Apply to Selection"); enabled: timeline.selection.length > 0; onTriggered: panel.apply(panel.picked) }
    }
    function keyOf(item) { return item.preset ? "p:" + item.path : (item.transition ? "t:" : "e:") + item.type }
    readonly property var topNames: ({ "Video Effects": qsTr("Video Effects"), "Video Transitions": qsTr("Video Transitions"),
                                       "Audio Effects": qsTr("Audio Effects"), "Audio Transitions": qsTr("Audio Transitions") })
    readonly property var presetByPath: {
        const map = {}
        for (const p of library.presets.concat(library.builtInPresets))
            map[p.path] = { folder: false, preset: true, name: p.name, path: p.path, video: p.video, transition: false, type: "" }
        return map
    }
    readonly property var catalogByKey: {
        const map = {}
        for (const c of catalog) map[(c.transition ? "t:" : "e:") + c.type] = c
        return map
    }
    function itemFor(key) {
        if (key.startsWith("p:")) return presetByPath[key.substring(2)] || null
        return catalogByKey[(key.startsWith("t:") ? "t:" : "e:") + key.substring(2)] || null
    }
    function newCustomBin() {
        const index = library.newCustomBin("")
        if (index >= 0) picked = { folder: true, custom: true, bin: index }
        return index
    }
    function deletePicked() {
        const p = picked
        if (!p || !p.custom) return false
        if (p.folder) {
            const bins = library.customBins
            const bin = p.bin
            const entry = bins[bin] || ({ items: [], name: "" })
            if (entry.items.length > 0) {
                confirm.ask(qsTr("Delete Bin?"), qsTr("\"%1\" and what's in it will be deleted.").arg(entry.name || p.name || ""),
                            qsTr("Delete"), () => library.deleteCustomBin(bin))
            } else { library.deleteCustomBin(p.bin) }
        } else
            library.removeFromCustomBin(p.bin, p.key)
        picked = null
        return true
    }
    property bool previewSource: false
    property var hovered: null
    property real hoveredY: 0
    property real previewAt: 0
    readonly property bool previewAnimates: !!hovered && (hovered.transition === true || String(hovered.type).startsWith("behavior")
                                                         || ["lightLeaks", "strobeLightModern"].indexOf(hovered.type) >= 0)
    readonly property int previewClip: previewSource ? (timeline.selection.find(id => timeline.clipIsVideo(id)) || 0) : 0
    property int previewFrame: 0
    Connections {
        target: program; enabled: panel.previewClip > 0
        function onPositionChanged() { if (!program.playing) panel.previewFrame = program.position }
        function onPlayingChanged() { if (!program.playing) panel.previewFrame = program.position }
    }
    onPreviewClipChanged: previewFrame = program.position
    function hoverItem(item, y) {
        if (!item || item.folder || item.preset || item.look || (item.video === false)) {
            hovered = null
            previewDelay.stop()
            return
        }
        hoveredY = y
        if (!hovered || hovered.type !== item.type || hovered.transition !== item.transition) {
            hovered = null
            pending = item
            previewAt = 0
            previewDelay.restart()
        }
    }
    property var pending: null
    function previewUrl(item, at) { return "image://fxpreview/" + (item.transition === true ? "t" : "e") + "/" + item.type + "/" + Math.round(at * 1000) }
    readonly property bool thumbnails: prefs.effectsPanelThumbnails === true
    readonly property bool byTask: prefs.effectsPanelByTask === true
    readonly property var shownCatalog: byTask
        ? catalog.map(i => i.task ? Object.assign({}, i, { category: "Video Effects/" + i.task }) : i)
        : catalog
    Timer { id: previewDelay; interval: 450; onTriggered: panel.hovered = panel.pending }
    Timer {
        interval: panel.previewClip > 0 ? 330 : 110; repeat: true; running: panel.previewAnimates && previewPopup.visible
        onTriggered: panel.previewAt = panel.previewAt >= 1 ? 0 : Math.min(1, panel.previewAt + 0.08)
    }
    readonly property var filterWords: filter.split(/\s+/).filter(w => w.length > 0)
    function near(a, b) {
        if (Math.abs(a.length - b.length) > 1) return false
        let i = 0
        while (i < a.length && i < b.length && a[i] === b[i]) ++i
        if (i === a.length || i === b.length) return true
        return a.substring(i + 1) === b.substring(i + 1) || a.substring(i + 1) === b.substring(i) || a.substring(i) === b.substring(i + 1)
    }
    function wordMatches(word, text) {
        if (text.indexOf(word) >= 0) return true
        if (word.length < 4) return false
        return text.split(/[^a-z0-9]+/).some(t => near(word, t) || (t.length > word.length && near(word, t.substring(0, word.length))))
    }
    function exactMatch(item) {
        const name = item.name.toLowerCase()
        return name.indexOf(filter) >= 0 || (item.aliases || []).some(a => a.toLowerCase().indexOf(filter) >= 0)
    }
    readonly property bool fuzzy: filter !== "" && !catalog.some(i => exactMatch(i))
    function matches(item) {
        if (badgeFilter && !hasBadges(item)) return false
        if (filter === "" || exactMatch(item)) return true
        if (!fuzzy) return false
        const text = [item.name.toLowerCase()].concat((item.aliases || []).map(a => a.toLowerCase())).join(" ")
        return filterWords.every(w => wordMatches(w, text))
    }
    readonly property bool onlyAccelerated: prefs.effectsFilterAccelerated === true
    readonly property bool only32: prefs.effectsFilter32 === true
    readonly property bool onlyYuv: prefs.effectsFilterYuv === true
    readonly property bool badgeFilter: onlyAccelerated || only32 || onlyYuv
    function hasBadges(item) {
        return (!onlyAccelerated || item.accelerated === true) && (!only32 || item.bits32 === true) && (!onlyYuv || item.yuv === true)
    }
    readonly property var rows: {
        const groups = {}
        for (const item of shownCatalog) {
            const parts = item.category.split("/")
            const top = parts[0], sub = parts[1] || ""
            groups[top] = groups[top] || {}
            groups[top][sub] = groups[top][sub] || []
            if (matches(item)) groups[top][sub].push(item)
        }
        const list = []
        const presetItems = badgeFilter ? [] : library.presets.filter(p => filter === "" || p.name.toLowerCase().indexOf(filter) >= 0)
        if (presetItems.length > 0 || (filter === "" && !badgeFilter)) {
            list.push({ folder: true, name: qsTr("Presets"), depth: 0, key: "Presets" })
            if (openFolders["Presets"] !== false || filter !== "")
                for (const p of presetItems)
                    list.push({ folder: false, depth: 1, preset: true, name: p.name, path: p.path, video: p.video,
                                transition: false, type: "", source: p.source })
        }
        const animations = badgeFilter ? [] : library.builtInPresets.filter(p => p.video && (filter === "" || p.name.toLowerCase().indexOf(filter) >= 0))
        if (animations.length > 0) {
            list.push({ folder: true, name: qsTr("Animation Presets"), depth: 0, key: "Animation Presets" })
            if (openFolders["Animation Presets"] !== false || filter !== "")
                for (const p of animations)
                    list.push({ folder: false, depth: 1, preset: true, name: p.name, path: p.path, video: true,
                                transition: false, type: "", source: "" })
        }
        const chains = badgeFilter ? [] : library.builtInPresets.filter(p => !p.video && (filter === "" || p.name.toLowerCase().indexOf(filter) >= 0))
        if (chains.length > 0) {
            list.push({ folder: true, name: qsTr("Audio Chains"), depth: 0, key: "Audio Chains" })
            if (openFolders["Audio Chains"] !== false || filter !== "")
                for (const p of chains)
                    list.push({ folder: false, depth: 1, preset: true, name: p.name, path: p.path, video: false,
                                transition: false, type: "", source: "" })
        }
        const looks = badgeFilter ? [] : library.looks.filter(l => filter === "" || l.name.toLowerCase().indexOf(filter) >= 0)
        if (looks.length > 0 || (filter === "" && !badgeFilter)) {
            list.push({ folder: true, name: qsTr("Color Studio Presets"), depth: 0, key: "Color Studio Presets" })
            if (openFolders["Color Studio Presets"] !== false || filter !== "")
                for (const sub of ["Cinematic", "Creative", "Filmstocks", "SpeedLooks", "Technical"]) {
                    const items = looks.filter(l => (l.folder || "Creative") === sub)
                    if (items.length === 0) continue
                    const key = "Color Studio Presets/" + sub
                    list.push({ folder: true, name: sub, depth: 1, key: key })
                    if (openFolders[key] === false && filter === "") continue
                    for (const l of items)
                        list.push({ folder: false, depth: 2, look: true, name: l.name, path: l.path, video: true,
                                    transition: false, type: "" })
                }
        }
        for (const top of ["Video Effects", "Video Transitions", "Audio Effects", "Audio Transitions"]) {
            if (!groups[top]) continue
            if (badgeFilter && !Object.keys(groups[top]).some(sub => groups[top][sub].length > 0)) continue
            list.push({ folder: true, name: panel.topNames[top] || top, depth: 0, key: top })
            if (!openFolders[top] && filter === "" && !badgeFilter) continue
            const subs = Object.keys(groups[top]).sort((a, b) => (a === "Plugins") - (b === "Plugins") || a.localeCompare(b))
            for (const sub of subs) {
                const items = groups[top][sub]
                if (items.length === 0) continue
                const key = top + "/" + sub
                list.push({ folder: true, name: sub, depth: 1, key: key })
                if (openFolders[key] === false && filter === "" && !badgeFilter) continue
                const nest = (prefix, depth, entries) => {
                    const leaves = entries.filter(e => e.category.split("/").length <= depth)
                    const deeper = {}
                    for (const e of entries) {
                        const parts = e.category.split("/")
                        if (parts.length > depth) (deeper[parts[depth]] = deeper[parts[depth]] || []).push(e)
                    }
                    for (const name of Object.keys(deeper).sort()) {
                        const k = prefix + "/" + name
                        list.push({ folder: true, name: name, depth: depth, key: k })
                        if (openFolders[k] === false && filter === "") continue
                        nest(k, depth + 1, deeper[name])
                    }
                    for (const item of leaves) list.push(Object.assign({ folder: false, depth: depth }, item))
                }
                nest(key, 2, items)
            }
        }
        const bins = library.customBins
        for (let b = 0; b < bins.length; ++b) {
            const key = "custom:" + b
            const items = bins[b].items.map(k => ({ key: k, item: itemFor(k) }))
                                     .filter(e => e.item && matches(e.item))
            if (filter !== "" && items.length === 0) continue
            list.push({ folder: true, custom: true, bin: b, name: bins[b].name, depth: 0, key: key })
            if (openFolders[key] === false && filter === "") continue
            for (const e of items) list.push(Object.assign({}, e.item, { depth: 1, custom: true, bin: b, key: e.key, folder: false }))
        }
        return list
    }
    function apply(item) {
        if (item.process) {
            audioProcessDialog.openFor(item.mode, item.op)
            return
        }
        if (item.look) {
            if (timeline.selection.length === 0)
                Ui.toast(qsTr("Select clips to apply the look to."))
            else {
                library.applyLook(item.path, timeline.selection)
                Ui.effectControlsRequested()
            }
            return
        }
        if (item.preset) {
            if (timeline.selection.length === 0)
                Ui.toast(qsTr("Select clips to apply the preset to."))
            else
                library.applyPreset(item.path, timeline.selection)
            return
        }
        if (item.transition) {
            if (!timeline.addTransition(program.position, item.video, !item.video, item.type,
                                        Ui.transitionFrames(item.video), false))
                Ui.toast(qsTr("Move the playhead to an edit point to add a transition."))
        } else if (timeline.selection.length > 0) {
            timeline.addEffect(timeline.selection, item.type)
            Ui.effectControlsRequested()
        } else
            Ui.toast(qsTr("Select a clip in the timeline, or drag the effect onto one."))
    }
    ColumnLayout {
        anchors.fill: parent; anchors.margins: 6; spacing: 6
        RowLayout {
            Layout.fillWidth: true
            PTextField {
                id: effectSearch; Layout.fillWidth: true; placeholderText: qsTr("Search effects and presets")
                Timer { id: effectSearchDelay; interval: 45; onTriggered: panel.filter = effectSearch.text.toLowerCase() }
                function flushSearch() {
                    effectSearchDelay.stop()
                    panel.filter = text.toLowerCase()
                }
                onTextChanged: {
                    if (text === "")
                        flushSearch()
                    else
                        effectSearchDelay.restart()
                }
                Keys.onDownPressed: {
                    flushSearch()
                    const first = panel.rows.findIndex(r => !r.folder)
                    if (first >= 0) {
                        effectsList.currentIndex = first
                        effectsList.forceActiveFocus()
                    }
                }
                Keys.onReturnPressed: {
                    flushSearch()
                    const top = panel.rows.find(r => !r.folder)
                    if (top) panel.apply(top)
                }
                onEscaped: text = ""
            }
            IconButton {
                objectName: "effectsPreviewSource"; icon: "film"; checked: panel.previewSource
                tip: qsTr("Preview from Source: show effects on the selected clip at the playhead")
                onClicked: panel.previewSource = !panel.previewSource
            }
            IconButton {
                objectName: "effectsThumbnails"; icon: "grid"; checked: panel.thumbnails; tip: qsTr("Show a thumbnail of each effect and transition")
                onClicked: prefs.set("effectsPanelThumbnails", !panel.thumbnails)
            }
            IconButton {
                objectName: "effectsByTask"; icon: "list"; checked: panel.byTask; tip: qsTr("Group video effects by task")
                onClicked: prefs.set("effectsPanelByTask", !panel.byTask)
            }
            Repeater {
                model: [
                    { key: "effectsFilterAccelerated", label: "", tip: qsTr("Accelerated Effects") },
                    { key: "effectsFilter32", label: "32", tip: qsTr("32-bit Color Effects") },
                    { key: "effectsFilterYuv", label: "YUV", tip: qsTr("YUV Effects") }
                ]
                Rectangle {
                    required property var modelData
                    objectName: modelData.key
                    readonly property bool on: prefs[modelData.key] === true
                    implicitWidth: Math.max(22, badgeText.implicitWidth + 10); implicitHeight: 22; radius: 3
                    color: on ? Qt.alpha(Style.accent, 0.35) : badgeMouse.containsMouse ? Style.hover : "transparent"; border.color: on ? Style.accent : Style.border
                    Icon { visible: modelData.label === ""; anchors.centerIn: parent; name: "accelerated"; size: 13; color: parent.on ? Style.text : Style.textDim }
                    Text {
                        id: badgeText; visible: modelData.label !== ""; anchors.centerIn: parent; text: modelData.label
                        color: parent.on ? Style.text : Style.textDim; font.family: Style.font; font.pixelSize: Style.small; font.bold: true
                    }
                    MouseArea { id: badgeMouse; anchors.fill: parent; hoverEnabled: true; onClicked: prefs.set(modelData.key, !parent.on) }
                    PTip { visible: badgeMouse.containsMouse; text: modelData.tip }
                    activeFocusOnTab: true; Accessible.role: Accessible.CheckBox; Accessible.name: modelData.tip; Accessible.checked: on
                    Accessible.onToggleAction: prefs.set(modelData.key, !on)
                    Accessible.onPressAction: prefs.set(modelData.key, !on)
                    Keys.onSpacePressed: prefs.set(modelData.key, !on)
                    border.width: activeFocus ? 2 : 1
                }
            }
            IconButton { icon: "folder"; tip: qsTr("Import Premiere Pro presets (.prfpst)"); onClicked: Ui.run("effects.importPremiere") }
            IconButton { icon: "plus"; tip: qsTr("New Custom Bin (Ctrl+/)"); onClicked: panel.newCustomBin() }
        }
        ListView {
            id: effectsList; objectName: "effectsList"; currentIndex: -1; keyNavigationEnabled: true
            Keys.onReturnPressed: { const r = panel.rows[currentIndex]; if (r && !r.folder) panel.apply(r) }
            Keys.onUpPressed: (event) => {
                if (currentIndex <= panel.rows.findIndex(r => !r.folder)) {
                    effectSearch.forceActiveFocus()
                    event.accepted = true
                } else { event.accepted = false }
            }
            onContentYChanged: if (panel.hovered || panel.pending) panel.hoverItem(null, 0)
            WheelScroller {}
            Layout.fillWidth: true; Layout.fillHeight: true; clip: true; model: panel.rows; boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            delegate: Rectangle {
                id: entry
                required property var modelData
                width: ListView.view.width
                readonly property bool showThumb: panel.thumbnails && !modelData.folder && modelData.video === true && !modelData.preset && !modelData.look
                height: showThumb ? 34 : 24
                readonly property bool isPicked: panel.picked !== null && panel.identity(panel.picked) === panel.identity(entry.modelData)
                color: drop.containsDrag ? Qt.alpha(Style.accent, 0.3) : isPicked ? Style.selection
                       : entry.ListView.isCurrentItem && entry.ListView.view.activeFocus ? Qt.alpha(Style.accent, 0.22)
                       : mouse.containsMouse ? Style.hover : "transparent"
                DropArea {
                    id: drop; anchors.fill: parent; enabled: entry.modelData.folder === true && entry.modelData.custom === true; keys: ["a1edit/effect"]
                    onDropped: if (Ui.dragMedia) library.addToCustomBin(entry.modelData.bin, panel.keyOf(Ui.dragMedia))
                }
                Row {
                    anchors.verticalCenter: parent.verticalCenter; x: 6 + entry.modelData.depth * 16; spacing: 6
                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        Rectangle {
                            visible: entry.modelData.transition === true && panel.isDefault(entry.modelData); anchors.centerIn: parent; width: parent.width + 5
                            height: parent.height + 5; radius: 3; color: "transparent"; border.color: Style.accent; border.width: 1.5
                        }
                        name: entry.modelData.folder ? ((panel.openFolders[entry.modelData.key] !== false || panel.filter !== "") ? "chevronDown" : "chevronRight")
                                                     : entry.modelData.preset || entry.modelData.look ? "star" : entry.modelData.transition ? "roll" : "fx"
                        size: entry.modelData.folder ? 10 : 13
                        color: entry.modelData.folder ? Style.textDim : entry.modelData.video ? Style.videoClip : Style.audioClip
                    }
                    Image {
                        objectName: "effectThumb"; visible: entry.showThumb; anchors.verticalCenter: parent.verticalCenter; width: 48; height: 27; asynchronous: true
                        sourceSize: Qt.size(96, 54); source: entry.showThumb ? panel.previewUrl(entry.modelData, 0.5) : ""
                    }
                    Icon { visible: entry.modelData.folder; anchors.verticalCenter: parent.verticalCenter; name: "folder"; size: 13; color: Style.folder }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter; text: entry.modelData.name; color: Style.text; font.family: Style.font
                        font.pixelSize: Style.body; renderType: Text.NativeRendering
                    }
                }
                Row {
                    objectName: "effectBadges"
                    visible: !entry.modelData.folder && entry.modelData.video === true && (entry.modelData.accelerated === true || entry.modelData.bits32 === true || entry.modelData.yuv === true)
                    anchors.right: parent.right; anchors.rightMargin: 8; anchors.verticalCenter: parent.verticalCenter; spacing: 4
                    Item {
                        width: 14; height: 14
                        Icon { visible: entry.modelData.accelerated === true; objectName: "badgeAccelerated"; anchors.centerIn: parent; name: "accelerated"; size: 12; color: Style.textDim }
                    }
                    Text {
                        objectName: "badge32"; width: 16; horizontalAlignment: Text.AlignHCenter; text: entry.modelData.bits32 === true ? "32" : ""
                        color: Style.textDim; font.family: Style.font; font.pixelSize: Style.small; font.bold: true
                    }
                    Text {
                        objectName: "badgeYuv"; width: 24; horizontalAlignment: Text.AlignHCenter; text: entry.modelData.yuv === true ? "YUV" : ""
                        color: Style.textDim; font.family: Style.font; font.pixelSize: Style.small; font.bold: true
                    }
                }
                MouseArea {
                    id: mouse; anchors.fill: parent; hoverEnabled: true; drag.target: entry.modelData.folder ? null : Ui.dragProxy; drag.threshold: 6
                    onPositionChanged: (event) => { if (!pressed) Ui.placeDragProxy(this, event.x, event.y); else Ui.followPointer(this, event.x, event.y) }
                    onContainsMouseChanged: {
                        if (containsMouse)
                            panel.hoverItem(entry.modelData, entry.mapToItem(panel, 0, 0).y)
                        else if ((panel.pending && panel.identity(panel.pending) === panel.identity(entry.modelData))
                                 || (panel.hovered && panel.identity(panel.hovered) === panel.identity(entry.modelData)))
                            panel.hoverItem(null, 0)
                    }
                    onPressed: (event) => Ui.placeDragProxy(this, event.x, event.y)
                    drag.onActiveChanged: {
                        if (drag.active) {
                            Ui.beginMediaDrag(entry.modelData, ["a1edit/effect"])
                            Ui.followPointer(mouse, mouse.mouseX, mouse.mouseY)
                        }
                        else
                            Ui.endMediaDrag()
                    }
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    onClicked: (event) => {
                        Ui.activePanel = "effects"
                        panel.picked = entry.modelData
                        if (event.button === Qt.RightButton) {
                            if (entry.modelData.custom)
                                customMenu.popup()
                            else if (entry.modelData.preset || entry.modelData.key === "Presets")
                                presetMenu.popup()
                            else if (entry.modelData.transition) transitionMenu.popup()
                            return
                        }
                        if (!entry.modelData.folder) return
                        const next = Object.assign({}, panel.openFolders)
                        next[entry.modelData.key] = panel.openFolders[entry.modelData.key] === false
                        panel.openFolders = next
                    }
                    onDoubleClicked: if (!entry.modelData.folder) panel.apply(entry.modelData)
                }
            }
        }
    }
    Rectangle {
        id: previewPopup; objectName: "effectsHoverPreview"; visible: panel.hovered !== null; z: 50; width: 204; height: previewName.height + 120
        x: Math.max(4, panel.width - width - 10)
        y: Math.max(4, Math.min(panel.height - height - 4, panel.hoveredY - height - 4 < 30 ? panel.hoveredY + 28 : panel.hoveredY - height - 4)); radius: 4
        color: Style.panel; border.color: Style.border
        Image {
            id: previewImage; x: 6; y: 6; width: 192; height: 108; asynchronous: true; retainWhileLoading: true; cache: false; source: !previewPopup.visible ? ""
                    : panel.previewClip > 0
                      ? timeline.effectPreviewUrl(panel.hovered.type, panel.hovered.transition === true, panel.previewClip, panel.previewFrame,
                                                  panel.previewAnimates ? panel.previewAt : 0.5)
                      : panel.previewUrl(panel.hovered, panel.previewAnimates ? panel.previewAt : 0.5)
        }
        Text {
            id: previewName; x: 6; y: 118; width: 192; text: panel.hovered ? panel.hovered.name + (panel.previewClip > 0 ? qsTr(" on the selected clip") : "") : ""
            color: Style.textDim; font.pixelSize: Style.small; elide: Text.ElideRight
        }
    }
}
