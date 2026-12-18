import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The Effects panel: video and audio effects and transitions in Premiere's
// folders. Drag onto a clip (or a cut, for transitions) or double-click to
// apply to the selection.
Item {
    id: panel
    property string filter: ""
    property var openFolders: ({"Video Effects": true, "Video Transitions": true, "Audio Effects": true, "Audio Transitions": true, "Color Studio Presets": false})
    // Built when the panel first shows (or the Audio Effects menu first
    // opens), not at startup: the list and its rows cost about 170 ms of
    // the start while the panel waited unseen behind another tab.
    property bool catalogWanted: false
    onVisibleChanged: if (visible) catalogWanted = true
    onFilterChanged: catalogWanted = true
    // Audio effects turned off in the Audio Plug-in Manager stay out.
    readonly property var catalog: { if (!catalogWanted) return []; timeline.pluginRevision; const off = Array.from(prefs.audioDisabledEffects || []); return timeline.effectList().filter(e => e.video !== false || e.transition || !off.includes(e.type)).concat(processEntries) }
    // The Process Audio dialog's operations, its generators and its analyses
    // as entries of the Audio Effects folders, where Audition lists them
    // (Normalize under Amplitude and Compression, Delete Silence under
    // Diagnostics...): they were in the dialog alone, so nobody looking for
    // Normalize among the effects found it. Applying one opens the dialog on
    // it. Found also by Audition's and Audacity's names for them.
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
        if (!dialog)
            return out
        const tags = { process: qsTr("process"), analyze: qsTr("analyze"), generate: qsTr("generate") }
        for (const mode of ["process", "analyze", "generate"])
            for (const entry of dialog.catalog[mode] || []) {
                const folder = mode === "generate" ? "Generate" : mode === "analyze" ? "Diagnostics" : processFolders[entry.op] || "Special"
                // Short names: "Repair (In/Out range, up to 0.5 s)" is "Repair (process)" in a list.
                const name = String(entry.name).replace(/ \(.*\)$/, "")
                out.push({ type: "process:" + mode + ":" + entry.op, name: name + " (" + tags[mode] + ")", category: "Audio Effects/" + folder,
                           video: false, transition: false, process: true, mode: mode, op: entry.op, aliases: processAliases[entry.op] || [] })
            }
        return out
    }
    // The row last clicked: Delete Custom Item (Backspace) acts on it when
    // it's a custom bin or an item in one.
    property var picked: null
    // What makes an entry itself: a custom bin by its index, anything else
    // by its key, or its type, path and name.
    function identity(e) {
        if (!e)
            return ""
        if (e.custom && e.folder)
            return "bin:" + e.bin
        return [e.custom ? "c" + e.bin : "", e.folder ? "f" : "i", e.key !== undefined ? e.key : (e.type || "") + "|" + (e.path || "") + "|" + (e.name || "")].join("/")
    }

    function isDefault(item) { return item.type === (item.video ? prefs.transitionVideoDefault : prefs.transitionAudioDefault) }
    // The list's right-click menus, one each for every row: they act on the
    // picked entry.
    PMenu {
        id: presetMenu
        PMenuItem {
            text: panel.picked && panel.picked.preset ? qsTr("Export Preset…") : qsTr("Export All Presets…")
            onTriggered: win.exportPresets(panel.picked && panel.picked.preset ? [panel.picked.path] : [])
        }
        PMenuItem { text: qsTr("Import Presets…"); onTriggered: Ui.run("effects.importPremiere") }
        // My own presets (not the built-in chains): name, type, description.
        PMenuItem {
            objectName: "presetPropertiesItem"
            visible: !!panel.picked && panel.picked.preset === true && !panel.picked.path.startsWith("builtin:")
            height: visible ? implicitHeight : 0
            text: qsTr("Preset Properties…")
            onTriggered: win.presetProperties(panel.picked.path)
        }
        PMenuItem {
            // Built-in presets can't be deleted; a saved one is asked about
            // first (it goes from disk, with no undo).
            visible: !!panel.picked && panel.picked.preset === true && !panel.picked.path.startsWith("builtin:")
            height: visible ? implicitHeight : 0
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
            visible: !!panel.picked && panel.picked.folder === true
            height: visible ? implicitHeight : 0
            text: qsTr("Rename")
            onTriggered: { const item = panel.picked; prompt.ask(qsTr("Rename Custom Bin"), item.name, (text) => library.renameCustomBin(item.bin, text)) }
        }
        PMenuItem { text: panel.picked && panel.picked.folder ? qsTr("Delete Custom Bin") : qsTr("Remove from Bin"); onTriggered: panel.deletePicked() }
    }
    PMenu {
        id: transitionMenu
        objectName: "transitionMenu"
        PMenuItem {
            objectName: "setDefaultTransition"
            text: qsTr("Set Selected as Default Transition")
            enabled: !!panel.picked && !panel.isDefault(panel.picked)
            onTriggered: prefs.set(panel.picked.video ? "transitionVideoDefault" : "transitionAudioDefault", panel.picked.type)
        }
        PMenuItem { text: qsTr("Apply to Selection"); enabled: timeline.selection.length > 0; onTriggered: panel.apply(panel.picked) }
    }
    function keyOf(item) { return item.preset ? "p:" + item.path : (item.transition ? "t:" : "e:") + item.type }
    // Shown names of the top groups (the keys stay English).
    readonly property var topNames: ({ "Video Effects": qsTr("Video Effects"), "Video Transitions": qsTr("Video Transitions"),
                                       "Audio Effects": qsTr("Audio Effects"), "Audio Transitions": qsTr("Audio Transitions") })
    // Presets and catalog entries by key, made once per change of either:
    // itemFor rebuilt the whole preset list for every custom-bin item, on
    // every search keystroke.
    readonly property var presetByPath: {
        const map = {}
        if (!catalogWanted)
            return map
        for (const p of library.presets.concat(library.builtInPresets))
            map[p.path] = { folder: false, preset: true, name: p.name, path: p.path, video: p.video, transition: false, type: "" }
        return map
    }
    readonly property var catalogByKey: {
        const map = {}
        for (const c of catalog)
            map[(c.transition ? "t:" : "e:") + c.type] = c
        return map
    }
    function itemFor(key) {
        if (key.startsWith("p:"))
            return presetByPath[key.substring(2)] || null
        return catalogByKey[(key.startsWith("t:") ? "t:" : "e:") + key.substring(2)] || null
    }
    // New Custom Bin (Ctrl+/ while the Effects panel is in front).
    function newCustomBin() {
        const index = library.newCustomBin("")
        if (index >= 0)
            picked = { folder: true, custom: true, bin: index }
        return index
    }
    // Delete Custom Item (Backspace): the picked custom bin, or the picked
    // item out of its custom bin. Built-in folders and effects stay.
    function deletePicked() {
        const p = picked
        if (!p || !p.custom)
            return false
        if (p.folder) {
            // A bin with items in it is asked about first.
            const bins = library.customBins
            const bin = p.bin
            const entry = bins[bin] || ({ items: [], name: "" })
            if (entry.items.length > 0) {
                confirm.ask(qsTr("Delete Bin?"), qsTr("\"%1\" and what's in it will be deleted.").arg(entry.name || p.name || ""),
                            qsTr("Delete"), () => library.deleteCustomBin(bin))
            } else {
                library.deleteCustomBin(p.bin)
            }
        } else
            library.removeFromCustomBin(p.bin, p.key)
        picked = null
        return true
    }

    // A search matches the shown name or a name another editor uses (Audacity's
    // "Noise Reduction" finds DeNoise).
    // Premiere 27's synonyms come with each effect; a typo of a letter
    // (one wrong, missing or extra, in words of four letters or more)
    // still finds it; the badge filters below narrow it.
    // The hover preview (Premiere 27): one shared view, shown after a short
    // rest on an effect or transition; transitions and animated effects
    // play while it shows, and nothing runs once it hides.
    property bool previewSource: false
    property var hovered: null
    property real hoveredY: 0
    property real previewAt: 0
    readonly property bool previewAnimates: !!hovered && (hovered.transition === true || String(hovered.type).startsWith("behavior")
                                                         || ["lightLeaks", "strobeLightModern"].indexOf(hovered.type) >= 0)
    readonly property int previewClip: previewSource ? (timeline.selection.find(id => timeline.clipIsVideo(id)) || 0) : 0
    // The playhead while it rests: the clip preview doesn't re-render on
    // every frame of playback.
    property int previewFrame: 0
    Connections {
        target: program
        enabled: panel.previewClip > 0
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
    // image://fxpreview for an item at a point of its run (0 to 1).
    function previewUrl(item, at) {
        return "image://fxpreview/" + (item.transition === true ? "t" : "e") + "/" + item.type + "/" + Math.round(at * 1000)
    }
    // Thumbnails in the rows (Premiere 27): off unless turned on; only
    // rows in view load theirs, at row size, off the GUI thread.
    readonly property bool thumbnails: prefs.effectsPanelThumbnails === true
    // By Task (Premiere 26's layout): video effects in folders for what
    // they're for (Correct Color, Move and Animate…), Legacy apart.
    readonly property bool byTask: prefs.effectsPanelByTask === true
    readonly property var shownCatalog: byTask
        ? catalog.map(i => i.task ? Object.assign({}, i, { category: "Video Effects/" + i.task }) : i)
        : catalog
    Timer { id: previewDelay; interval: 450; onTriggered: panel.hovered = panel.pending }
    // On the selected clip each step composes the frame on the GUI thread,
    // so it steps a third as often there.
    Timer {
        interval: panel.previewClip > 0 ? 330 : 110
        repeat: true
        running: panel.previewAnimates && previewPopup.visible
        onTriggered: panel.previewAt = panel.previewAt >= 1 ? 0 : Math.min(1, panel.previewAt + 0.08)
    }
    readonly property var filterWords: filter.split(/\s+/).filter(w => w.length > 0)
    function near(a, b) {
        // Edit distance of at most one, without building a table.
        if (Math.abs(a.length - b.length) > 1)
            return false
        let i = 0
        while (i < a.length && i < b.length && a[i] === b[i])
            ++i
        if (i === a.length || i === b.length)
            return true
        return a.substring(i + 1) === b.substring(i + 1) || a.substring(i + 1) === b.substring(i) || a.substring(i) === b.substring(i + 1)
    }
    function wordMatches(word, text) {
        if (text.indexOf(word) >= 0)
            return true
        if (word.length < 4)
            return false
        return text.split(/[^a-z0-9]+/).some(t => near(word, t) || (t.length > word.length && near(word, t.substring(0, word.length))))
    }
    // Category paths and localized synonyms only change with the catalog.
    function searchNames(item) {
        return [item.name.toLowerCase()].concat((item.aliases || []).map(a => a.toLowerCase()))
    }
    readonly property var searchCatalog: shownCatalog.map(item => ({
        item: item, names: searchNames(item), path: item.category.split("/")
    }))
    function exactMatch(names) {
        return names.some(name => name.includes(filter))
    }
    // Typos are forgiven only when nothing matches as typed, so a search
    // that finds something never fills up with near misses.
    readonly property bool fuzzy: filter !== "" && !searchCatalog.some(entry => exactMatch(entry.names))
    function matches(item, names) {
        if (badgeFilter && !hasBadges(item))
            return false
        if (filter === "")
            return true
        names = names || searchNames(item)
        if (exactMatch(names))
            return true
        if (!fuzzy)
            return false
        // Every word somewhere in the name or a synonym, typos allowed.
        const text = names.join(" ")
        return filterWords.every(w => wordMatches(w, text))
    }
    // The Accelerated, 32-bit and YUV filters (the buttons by the search):
    // with any on, only video effects and transitions with every badge
    // turned on show, and no presets or looks.
    readonly property bool onlyAccelerated: prefs.effectsFilterAccelerated === true
    readonly property bool only32: prefs.effectsFilter32 === true
    readonly property bool onlyYuv: prefs.effectsFilterYuv === true
    readonly property bool badgeFilter: onlyAccelerated || only32 || onlyYuv
    function hasBadges(item) {
        return (!onlyAccelerated || item.accelerated === true) && (!only32 || item.bits32 === true) && (!onlyYuv || item.yuv === true)
    }

    // Flattened tree rows: folders then their items.
    readonly property var rows: {
        if (!catalogWanted)
            return []
        const groups = {}
        for (const entry of searchCatalog) {
            if (!matches(entry.item, entry.names))
                continue
            const parts = entry.path
            const top = parts[0], sub = parts[1] || ""
            groups[top] = groups[top] || {}
            groups[top][sub] = groups[top][sub] || []
            groups[top][sub].push(entry)
        }
        const list = []
        // Presets first, as Premiere lists them.
        const presetItems = badgeFilter ? [] : library.presets.filter(p => filter === "" || p.name.toLowerCase().indexOf(filter) >= 0)
        if (presetItems.length > 0 || (filter === "" && !badgeFilter)) {
            list.push({ folder: true, name: qsTr("Presets"), depth: 0, key: "Presets" })
            if (openFolders["Presets"] !== false || filter !== "")
                for (const p of presetItems)
                    list.push({ folder: false, depth: 1, preset: true, name: p.name, path: p.path, video: p.video,
                                transition: false, type: "", source: p.source })
        }
        // Animation Presets (Premiere 25.5): grow, pop, wiggle and light
        // sweep for titles and logos; presets, so not under a badge filter.
        const animations = badgeFilter ? [] : library.builtInPresets.filter(p => p.video && (filter === "" || p.name.toLowerCase().indexOf(filter) >= 0))
        if (animations.length > 0) {
            list.push({ folder: true, name: qsTr("Animation Presets"), depth: 0, key: "Animation Presets" })
            if (openFolders["Animation Presets"] !== false || filter !== "")
                for (const p of animations)
                    list.push({ folder: false, depth: 1, preset: true, name: p.name, path: p.path, video: true,
                                transition: false, type: "", source: "" })
        }
        // Audio Chains: the built-in restoration and speech chains.
        const chains = badgeFilter ? [] : library.builtInPresets.filter(p => !p.video && (filter === "" || p.name.toLowerCase().indexOf(filter) >= 0))
        if (chains.length > 0) {
            list.push({ folder: true, name: qsTr("Audio Chains"), depth: 0, key: "Audio Chains" })
            if (openFolders["Audio Chains"] !== false || filter !== "")
                for (const p of chains)
                    list.push({ folder: false, depth: 1, preset: true, name: p.name, path: p.path, video: false,
                                transition: false, type: "", source: "" })
        }
        // Color Studio Presets: the built-in looks in Premiere's five subfolders,
        // plus imported ones under Creative.
        const looks = badgeFilter ? [] : library.looks.filter(l => filter === "" || l.name.toLowerCase().indexOf(filter) >= 0)
        if (looks.length > 0 || (filter === "" && !badgeFilter)) {
            list.push({ folder: true, name: qsTr("Color Studio Presets"), depth: 0, key: "Color Studio Presets" })
            if (openFolders["Color Studio Presets"] !== false || filter !== "")
                for (const sub of ["Cinematic", "Creative", "Filmstocks", "SpeedLooks", "Technical"]) {
                    const items = looks.filter(l => (l.folder || "Creative") === sub)
                    if (items.length === 0)
                        continue
                    const key = "Color Studio Presets/" + sub
                    list.push({ folder: true, name: sub, depth: 1, key: key })
                    if (openFolders[key] === false && filter === "")
                        continue
                    for (const l of items)
                        list.push({ folder: false, depth: 2, look: true, name: l.name, path: l.path, video: true,
                                    transition: false, type: "" })
                }
        }
        for (const top of ["Video Effects", "Video Transitions", "Audio Effects", "Audio Transitions"]) {
            if (!groups[top])
                continue
            // A badge filter opens every folder with a match, as a search does.
            list.push({ folder: true, name: panel.topNames[top] || top, depth: 0, key: top })
            if (!openFolders[top] && filter === "" && !badgeFilter)
                continue
            // Plugins (third-party audio plug-ins) come last, as in Premiere.
            const subs = Object.keys(groups[top]).sort((a, b) => (a === "Plugins") - (b === "Plugins") || a.localeCompare(b))
            for (const sub of subs) {
                const items = groups[top][sub]
                if (items.length === 0)
                    continue
                const key = top + "/" + sub
                list.push({ folder: true, name: sub, depth: 1, key: key })
                if (openFolders[key] === false && filter === "" && !badgeFilter)
                    continue
                // Deeper folders (Plugins > LADSPA > maker) nest further.
                const nest = (prefix, depth, entries) => {
                    const leaves = []
                    const deeper = {}
                    for (const e of entries) {
                        const parts = e.path
                        if (parts.length > depth)
                            (deeper[parts[depth]] = deeper[parts[depth]] || []).push(e)
                        else
                            leaves.push(e.item)
                    }
                    for (const name of Object.keys(deeper).sort()) {
                        const k = prefix + "/" + name
                        list.push({ folder: true, name: name, depth: depth, key: k })
                        if (openFolders[k] === false && filter === "")
                            continue
                        nest(k, depth + 1, deeper[name])
                    }
                    for (const item of leaves)
                        list.push(Object.assign({ folder: false, depth: depth }, item))
                }
                nest(key, 2, items)
            }
        }
        // Custom bins last, as Premiere lists them.
        const bins = library.customBins
        for (let b = 0; b < bins.length; ++b) {
            const key = "custom:" + b
            const items = bins[b].items.map(k => ({ key: k, item: itemFor(k) }))
                                     .filter(e => e.item && matches(e.item))
            if (filter !== "" && items.length === 0)
                continue
            list.push({ folder: true, custom: true, bin: b, name: bins[b].name, depth: 0, key: key })
            if (openFolders[key] === false && filter === "")
                continue
            for (const e of items)
                list.push(Object.assign({}, e.item, { depth: 1, custom: true, bin: b, key: e.key, folder: false }))
        }
        return list
    }

    function apply(item) {
        if (item.process) {
            // The dialog says so itself when it needs clips and none are picked.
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
                                        Ui.transitionFrames(item.video), false)) // the playhead's cut
                Ui.toast(qsTr("Move the playhead to an edit point to add a transition."))
        } else if (timeline.selection.length > 0) {
            timeline.addEffect(timeline.selection, item.type)
            Ui.effectControlsRequested()
        } else
            Ui.toast(qsTr("Select a clip in the timeline, or drag the effect onto one."))
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 6
        spacing: 6
        // The search and its buttons share a row while the search keeps
        // room to type in; a narrower panel puts the buttons below it.
        GridLayout {
            Layout.fillWidth: true
            columns: panel.width - 12 >= effectButtons.implicitWidth + columnSpacing + 160 ? 2 : 1
            columnSpacing: 5
            rowSpacing: 6
            PSearchField {
                id: effectSearch
                objectName: "effectSearch"
                Layout.fillWidth: true
                placeholderText: qsTr("Search effects and presets")
                // Coalesce rapid typing while keeping clear/Enter/Down instant (#119).
                Timer {
                    id: effectSearchDelay
                    interval: 45
                    onTriggered: panel.filter = effectSearch.text.toLowerCase()
                }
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
                // A keyboard path: Down into the results, Enter applies the
                // top hit, Escape clears the search.
                Keys.onDownPressed: {
                    flushSearch()
                    const first = panel.rows.findIndex(r => !r.folder)
                    if (first >= 0) {
                        effectsList.currentIndex = first
                        effectsList.forceActiveFocus()
                    }
                }
                Keys.onReturnPressed: applyFirst()
                Keys.onEnterPressed: applyFirst()
                function applyFirst() {
                    flushSearch()
                    const top = panel.rows.find(r => !r.folder)
                    if (top)
                        panel.apply(top)
                }
                onEscaped: text = ""
            }
            RowLayout {
                id: effectButtons
                // Preview from Source: the hover preview on the selected clip.
                IconButton {
                    objectName: "effectsPreviewSource"
                    icon: "film"
                    checked: panel.previewSource
                    tip: qsTr("Preview from Source: show effects on the selected clip at the playhead")
                    onClicked: panel.previewSource = !panel.previewSource
                }
                IconButton {
                    objectName: "effectsThumbnails"
                    icon: "grid"
                    checked: panel.thumbnails
                    tip: qsTr("Show a thumbnail of each effect and transition")
                    onClicked: prefs.set("effectsPanelThumbnails", !panel.thumbnails)
                }
                IconButton {
                    objectName: "effectsByTask"
                    icon: "list"
                    checked: panel.byTask
                    tip: qsTr("Group video effects by task")
                    onClicked: prefs.set("effectsPanelByTask", !panel.byTask)
                }
                // Show only effects that are accelerated, 32-bit or YUV.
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
                        implicitWidth: Math.max(22, badgeText.implicitWidth + 10)
                        implicitHeight: 22
                        radius: 3
                        color: on ? Qt.alpha(Style.accent, 0.35) : badgeMouse.containsMouse ? Style.hover : "transparent"
                        border.color: on ? Style.accent : Style.border
                        Icon { visible: modelData.label === ""; anchors.centerIn: parent; name: "accelerated"; size: 13; color: parent.on ? Style.text : Style.textDim }
                        Text {
                            id: badgeText
                            visible: modelData.label !== ""
                            anchors.centerIn: parent
                            text: modelData.label
                            color: parent.on ? Style.text : Style.textDim
                            font.family: Style.font
                            font.pixelSize: Style.small
                            font.bold: true
                        }
                        MouseArea {
                            id: badgeMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            onClicked: prefs.set(modelData.key, !parent.on)
                        }
                        PTip { visible: badgeMouse.containsMouse; text: modelData.tip }
                        // A check box to the keyboard and screen readers.
                        activeFocusOnTab: true
                        Accessible.role: Accessible.CheckBox
                        Accessible.name: modelData.tip
                        Accessible.checked: on
                        Accessible.onToggleAction: prefs.set(modelData.key, !on)
                        Accessible.onPressAction: prefs.set(modelData.key, !on)
                        Keys.onSpacePressed: prefs.set(modelData.key, !on)
                        border.width: activeFocus ? 2 : 1
                    }
                }
                IconButton { icon: "folder"; tip: qsTr("Import Premiere Pro presets (.prfpst)"); onClicked: Ui.run("effects.importPremiere") }
                IconButton { icon: "plus"; tip: qsTr("New Custom Bin (Ctrl+/)"); onClicked: panel.newCustomBin() }
            }
        }
        ListView {
            id: effectsList
            objectName: "effectsList"
            currentIndex: -1
            keyNavigationEnabled: true
            Keys.onReturnPressed: { const r = panel.rows[currentIndex]; if (r && !r.folder) panel.apply(r) }
            Keys.onUpPressed: (event) => {
                if (currentIndex <= panel.rows.findIndex(r => !r.folder)) {
                    effectSearch.forceActiveFocus()
                    event.accepted = true
                } else {
                    event.accepted = false
                }
            }
            // The hover preview goes when the rows move under a still pointer.
            onContentYChanged: if (panel.hovered || panel.pending) panel.hoverItem(null, 0)
            WheelScroller {}
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: panel.rows
            Text {
                visible: effectsList.count === 0 && panel.filter !== ""
                parent: effectsList
                anchors.centerIn: parent
                width: Math.max(0, parent.width - 16)
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                text: qsTr("No matching effects or presets")
                color: Style.textDim
                font.pixelSize: Style.body
            }
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            delegate: Rectangle {
                id: entry
                required property var modelData
                width: ListView.view.width
                readonly property bool showThumb: panel.thumbnails && !modelData.folder && modelData.video === true && !modelData.preset && !modelData.look
                height: showThumb ? 34 : 24
                // Only the one row: built-in effects carry no key, so they
                // are told apart by type, path and name.
                readonly property bool isPicked: panel.picked !== null && panel.identity(panel.picked) === panel.identity(entry.modelData)
                color: drop.containsDrag ? Qt.alpha(Style.accent, 0.3) : isPicked ? Style.selection
                       : entry.ListView.isCurrentItem && entry.ListView.view.activeFocus ? Qt.alpha(Style.accent, 0.22)
                       : mouse.containsMouse ? Style.hover : "transparent"
                // Drag an effect, transition or preset onto a custom bin to add it.
                DropArea {
                    id: drop
                    anchors.fill: parent
                    enabled: entry.modelData.folder === true && entry.modelData.custom === true
                    keys: ["a1edit/effect"]
                    onDropped: if (Ui.dragMedia) library.addToCustomBin(entry.modelData.bin, panel.keyOf(Ui.dragMedia))
                }
                Row {
                    anchors.verticalCenter: parent.verticalCenter
                    x: 6 + entry.modelData.depth * 16
                    spacing: 6
                    Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        // The default transition's icon is outlined, as in Premiere.
                        Rectangle {
                            visible: entry.modelData.transition === true && panel.isDefault(entry.modelData)
                            anchors.centerIn: parent
                            width: parent.width + 5
                            height: parent.height + 5
                            radius: 3
                            color: "transparent"
                            border.color: Style.accent
                            border.width: 1.5
                        }
                        name: entry.modelData.folder ? ((panel.openFolders[entry.modelData.key] !== false || panel.filter !== "") ? "chevronDown" : "chevronRight")
                                                     : entry.modelData.preset || entry.modelData.look ? "star" : entry.modelData.transition ? "roll" : "fx"
                        size: entry.modelData.folder ? 10 : 13
                        color: entry.modelData.folder ? Style.textDim : entry.modelData.video ? Style.videoClip : Style.audioClip
                    }
                    Image {
                        objectName: "effectThumb"
                        visible: entry.showThumb
                        anchors.verticalCenter: parent.verticalCenter
                        width: 48
                        height: 27
                        asynchronous: true
                        sourceSize: Qt.size(96, 54)
                        source: entry.showThumb ? panel.previewUrl(entry.modelData, 0.5) : ""
                    }
                    Icon {
                        visible: entry.modelData.folder
                        anchors.verticalCenter: parent.verticalCenter
                        name: "folder"
                        size: 13
                        color: Style.folder
                    }
                    Text {
                        anchors.verticalCenter: parent.verticalCenter
                        text: entry.modelData.name
                        color: Style.text
                        font.family: Style.font
                        font.pixelSize: Style.body
                        renderType: Text.NativeRendering
                    }
                }
                // Its badges at the right, as Premiere's columns.
                Row {
                    objectName: "effectBadges"
                    visible: !entry.modelData.folder && entry.modelData.video === true && (entry.modelData.accelerated === true || entry.modelData.bits32 === true || entry.modelData.yuv === true)
                    anchors.right: parent.right
                    anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 4
                    Item {
                        width: 14; height: 14
                        Icon { visible: entry.modelData.accelerated === true; objectName: "badgeAccelerated"; anchors.centerIn: parent; name: "accelerated"; size: 12; color: Style.textDim }
                    }
                    Text {
                        objectName: "badge32"
                        width: 16
                        horizontalAlignment: Text.AlignHCenter
                        text: entry.modelData.bits32 === true ? "32" : ""
                        color: Style.textDim
                        font.family: Style.font
                        font.pixelSize: Style.small
                        font.bold: true
                    }
                    Text {
                        objectName: "badgeYuv"
                        width: 24
                        horizontalAlignment: Text.AlignHCenter
                        text: entry.modelData.yuv === true ? "YUV" : ""
                        color: Style.textDim
                        font.family: Style.font
                        font.pixelSize: Style.small
                        font.bold: true
                    }
                }
                MouseArea {
                    id: mouse
                    anchors.fill: parent
                    hoverEnabled: true
                    drag.target: entry.modelData.folder ? null : Ui.dragProxy
                    drag.threshold: 6
                    onPositionChanged: (event) => { if (!pressed) Ui.placeDragProxy(this, event.x, event.y); else Ui.followPointer(this, event.x, event.y) }
                    onContainsMouseChanged: {
                        if (containsMouse)
                            panel.hoverItem(entry.modelData, entry.mapToItem(panel, 0, 0).y)
                        // By identity: rows are rebuilt as fresh objects.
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
                            else if (entry.modelData.transition)
                                transitionMenu.popup()
                            return
                        }
                        if (!entry.modelData.folder)
                            return
                        const next = Object.assign({}, panel.openFolders)
                        next[entry.modelData.key] = panel.openFolders[entry.modelData.key] === false
                        panel.openFolders = next
                    }
                    onDoubleClicked: if (!entry.modelData.folder) panel.apply(entry.modelData)
                }
            }
        }
    }
    // The hover preview, beside the hovered row.
    Rectangle {
        id: previewPopup
        objectName: "effectsHoverPreview"
        visible: panel.hovered !== null
        z: 50
        width: 204
        height: previewName.height + 120
        x: Math.max(4, panel.width - width - 10)
        y: Math.max(4, Math.min(panel.height - height - 4, panel.hoveredY - height - 4 < 30 ? panel.hoveredY + 28 : panel.hoveredY - height - 4))
        radius: 4
        color: Style.panel
        border.color: Style.border
        Image {
            id: previewImage
            x: 6; y: 6
            width: 192; height: 108
            // Built-in previews render off the GUI thread and keep the last
            // frame up while the next one comes; on the selected clip it's
            // drawn from the sequence here.
            asynchronous: true
            retainWhileLoading: true
            cache: false
            source: !previewPopup.visible ? ""
                    : panel.previewClip > 0
                      ? timeline.effectPreviewUrl(panel.hovered.type, panel.hovered.transition === true, panel.previewClip, panel.previewFrame,
                                                  panel.previewAnimates ? panel.previewAt : 0.5)
                      : panel.previewUrl(panel.hovered, panel.previewAnimates ? panel.previewAt : 0.5)
        }
        Text {
            id: previewName
            x: 6
            y: 118
            width: 192
            text: panel.hovered ? panel.hovered.name + (panel.previewClip > 0 ? qsTr(" on the selected clip") : "") : ""
            color: Style.textDim
            font.pixelSize: Style.small
            elide: Text.ElideRight
        }
    }
}
