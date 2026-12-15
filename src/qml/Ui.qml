pragma Singleton
import QtQuick
QtObject {
    id: ui
    property string tool: "select"
    property int openMenus: 0
    property var textMenu: null
    function openTextMenu(field, position) {
        if (!textMenu) textMenu = Qt.createComponent("TextEditMenu.qml").createObject(null)
        textMenu.openFor(field, position)
    }
    property real devicePixelRatio: 2
    property bool safeMarginsSource: false
    property var editFeedback: null
    property bool snapping: true
    property bool selectionFollowsPlayhead: false
    property bool safeMargins: false
    property string directManipulation: "transform"
    property string statusHint: ""
    property string colorHud: ""
    property real colorHudStamp: 0
    property var scrubbing: null
    function keyText(id) {
        if (typeof keymap === "undefined" || !keymap) return ""
        keymap.revision
        return keymap.shortcutText(id)
    }
    function fileUrl(path) {
        const p = String(path).replace(/\\/g, "/")
        const parts = p.split("/").map((part, i) => i <= 1 && /^[A-Za-z]:$/.test(part) ? part : encodeURIComponent(part))
        return (p.startsWith("/") ? "file://" : "file:///") + parts.join("/")
    }
    function mediaPathOf(key) {
        if (!key || key.startsWith("sequence://")) return ""
        if (key.startsWith("subclip://")) {
            const s = (mediaPool.subclips || []).find(x => x.key === key)
            return s ? s.path : ""
        }
        return key
    }
    function localPath(url) {
        const t = String(url)
        if (!t.startsWith("file:")) return t
        let rest = t.replace(/^file:/, "").replace(/^\/\/localhost\//i, "///")
        if (rest.startsWith("///")) rest = rest.slice(2)
        rest = decodeURIComponent(rest)
        return /^\/[A-Za-z]:/.test(rest) ? rest.slice(1) : rest
    }
    function shareClip(id, frame, previous) {
        const was = previous && previous.__parts
        const got = timeline.clipParts(id || 0, frame, was || [])
        const count = got.count
        let changed = !was || was.length !== count
        let texts = was
        if (changed || got.at.length) {
            texts = was ? was.slice(0, count) : []
            texts.length = count
            const at = got.at, sent = got.texts
            for (let i = 0; i < at.length; ++i) texts[at[i]] = sent[i]
            changed = true
        }
        if (!changed) return previous
        const kept = (i) => was && was[i] === texts[i]
        let next = {}
        if (texts.length) {
            next = kept(0) ? Object.assign({}, previous) : JSON.parse(texts[0])
            const old = previous && previous.effects || []
            const oldAt = previous && previous.__at || []
            const at = []
            next.effects = []
            for (let k = 1; k < texts.length;) {
                const i = next.effects.length, o = old[i], r = oldAt[i]
                const place = o && r && r[0] === k
                let e = null, params, strings
                if (place && kept(k)) {
                    params = r[1]
                    strings = r[2]
                } else {
                    e = JSON.parse(texts[k])
                    params = e.paramCount
                    strings = e.stringCount
                    delete e.paramCount
                    delete e.stringCount
                }
                const end = k + 1 + params + strings
                const layout = place && r[1] === params && r[2] === strings
                let same = layout && e === null
                for (let j = k + 1; same && j < end; ++j) same = kept(j)
                if (same) {
                    next.effects.push(o)
                } else {
                    if (e === null) e = Object.assign({}, o)
                    e.params = new Array(params)
                    for (let j = 0; j < params; ++j) e.params[j] = layout && kept(k + 1 + j) ? o.params[j] : JSON.parse(texts[k + 1 + j])
                    e.strings = new Array(strings)
                    for (let j = 0; j < strings; ++j)
                        e.strings[j] = layout && kept(k + 1 + params + j) ? o.strings[j] : JSON.parse(texts[k + 1 + params + j])
                    next.effects.push(e)
                }
                at.push([k, params, strings])
                k = end
            }
            Object.defineProperty(next, "__at", { value: at, enumerable: false })
        }
        Object.defineProperty(next, "__parts", { value: texts, enumerable: false })
        return next
    }
    property var stableLists: ({})
    function keyValueAt(keys, frame, fallback) {
        if (!keys || keys.length === 0) return fallback
        if (frame <= keys[0].frame) return keys[0].value
        for (let i = 1; i < keys.length; ++i)
            if (frame <= keys[i].frame) {
                const a = keys[i - 1], b = keys[i]
                return b.frame === a.frame ? b.value : a.value + (b.value - a.value) * (frame - a.frame) / (b.frame - a.frame)
            }
        return keys[keys.length - 1].value
    }
    function stable(key, list) {
        const was = stableLists[key]
        if (was && was.length === list.length && was.every((x, i) => x === list[i])) return was
        stableLists[key] = list
        return list
    }
    function transitionFrames(video) {
        const value = Number(video ? prefs.timelineVideoTransitionFrames : prefs.audioTransitionFrames)
        const unit = video ? prefs.timelineVideoTransitionUnit : prefs.audioTransitionUnit
        return Math.max(1, Math.round(unit === "seconds" ? value * timeline.fps : value))
    }
    function stillFrames() {
        const value = Number(prefs.timelineStillSeconds)
        return Math.max(1, Math.round(prefs.timelineStillUnit === "frames" ? value : value * timeline.fps))
    }
    property string activeMonitor: "program"
    property string activePanel: "timeline"
    property string hoveredPanel: ""
    property string maximizedPanel: ""
    property real pxPerFrame: 4
    property string selectedMedia: ""
    property var projectSelection: []
    property int maskDrawClip: 0
    property int maskClip: 0
    property int maskEffect: -1
    property int maskSlot: 1
    property bool maskClipLevel: false
    property bool penDrawing: false
    property int drawnPoints: 0
    property int drawnUndone: 0
    signal drawUndo()
    signal drawRedo()
    function maskKey(slot, suffix) { return slot > 1 ? "mask" + slot + suffix : "mask" + suffix }
    readonly property int maxMasks: 4
    function freeMaskSlot(used) {
        for (let k = 1; k <= maxMasks; ++k)
            if (used.indexOf(k) < 0) return k
        return 0
    }
    property var colorPanel: null
    function filterTemplates(all, query, source, sort) {
        const q = (query || "").trim().toLowerCase()
        const byName = (a, b) => a.name.localeCompare(b.name)
        return all.filter(t => (source === 0 || (source === 1 && t.builtIn) || (source === 2 && !t.builtIn && !t.folder) || (source === 3 && !!t.folder))
                               && (q === "" || (t.name + " " + (t.description || "") + " " + (t.keywords || []).join(" ")).toLowerCase().indexOf(q) >= 0))
                  .sort(sort === 1 ? (a, b) => (b.modified || 0) - (a.modified || 0) || byName(a, b)
                        : sort === 2 ? (a, b) => (a.type || 0) - (b.type || 0) || byName(a, b) : byName)
    }
    function pickMask(clipId, effect, slot) { maskClip = clipId; maskEffect = effect; maskSlot = slot || 1 }
    property int projectBin: 0
    property var dragMedia: null
    property var pickedMarkers: []
    property bool dropPreview: false
    property var selectedTransition: null
    property var selectedTransitions: []
    property int sourceStreamMode: 0
    property var selectedGap: null
    property Item dragProxy: null
    property Item voiceOverRecorder: null
    readonly property bool voiceActive: String(timeline.activeName).startsWith(qsTr("Voice"))
    property var voiceOverSettings: null
    property var transitionDialog: null
    function transitionName(type) { return transitionNames[type] || type }
    readonly property var transitionInfo: {
        const names = {}, video = [], audio = []
        for (const t of timeline.transitionCatalog()) {
            names[t.type] = t.name
            if (t.listed) (t.video ? video : audio).push(t.type)
        }
        return { names: names, video: video, audio: audio }
    }
    readonly property var transitionNames: transitionInfo.names
    readonly property var videoTransitions: transitionInfo.video
    readonly property var audioTransitions: transitionInfo.audio
    property var registry: null
    readonly property var allPanels: ["source", "effectControls", "mixer", "clipMixer", "lumetri", "scopes", "program",
                                      "project", "effects", "graphics", "markers", "history", "text", "sound",
                                      "info", "metadata", "events", "progress", "browser", "reference", "timecode", "properties", "templates", "colorManagement", "audioAnalysis", "search",
                                      "stockAudio", "stockImages", "gifs", "sequenceIndex", "clipGrid"]
    readonly property var builtInWorkspaces: [
        { id: "editing", name: qsTr("Editing"),
          frames: { A: ["source", "effectControls", "mixer", "lumetri", "scopes"], B: ["program"], C: [],
                    D: ["project", "browser", "effects", "graphics", "markers", "history", "text"] },
          sizes: { a: 0.42, c: 0, d: 0.25, top: 0.5 } },
        { id: "assembly", name: qsTr("Assembly"),
          frames: { A: ["project", "markers"], B: ["source", "effectControls", "mixer"], C: ["program"],
                    D: ["effects", "graphics", "history", "lumetri", "scopes"] },
          sizes: { a: 0.36, c: 0.34, d: 0.22, top: 0.55 } },
        { id: "color", name: qsTr("Color"), mode: "color",
          frames: { A: ["colorManagement", "scopes"], B: ["program"], C: ["clipGrid", "properties", "effectControls", "lumetri", "project"],
                    D: ["source", "effects", "markers", "history", "mixer", "graphics"] },
          sizes: { a: 0.2, c: 0.25, d: 0.24, top: 0.68 } },
        { id: "colorScopes", name: qsTr("Color Scopes"), mode: "color",
          frames: { A: ["scopes", "colorManagement"], B: ["program"], C: ["clipGrid", "properties", "effectControls", "lumetri", "project"],
                    D: ["source", "effects", "markers", "history", "mixer", "graphics"] },
          sizes: { a: 0.3, c: 0.22, d: 0.24, top: 0.64 } },
        { id: "effects", name: qsTr("Effects"),
          frames: { A: ["effectControls", "source", "mixer", "lumetri", "scopes"], B: ["program"], C: ["effects", "graphics"],
                    D: ["project", "markers", "history"] },
          sizes: { a: 0.34, c: 0.22, d: 0.22, top: 0.55 } },
        { id: "audio", name: qsTr("Audio"),
          frames: { A: ["mixer", "clipMixer", "effectControls", "source"], B: ["program"], C: ["sound"],
                    D: ["project", "effects", "markers", "history", "graphics", "lumetri", "scopes"] },
          sizes: { a: 0.46, c: 0.22, d: 0.26, top: 0.55 } },
        { id: "graphics", name: qsTr("Graphics"),
          frames: { A: ["source", "effectControls", "mixer"], B: ["program"], C: ["graphics", "text", "effects", "templates", "properties"],
                    D: ["project", "markers", "history", "lumetri", "scopes"] },
          sizes: { a: 0.3, c: 0.24, d: 0.24, top: 0.55 } },
        { id: "essentials", name: qsTr("Essentials"),
          frames: { A: ["source", "effectControls", "properties", "mixer", "metadata"], B: ["program"], C: [],
                    D: ["project", "browser", "effects", "markers", "history", "info"] },
          sizes: { a: 0.4, c: 0, d: 0.28, top: 0.52 } },
        { id: "starter", name: qsTr("Starter"),
          frames: { A: ["project", "browser"], B: ["program"], C: ["properties", "effectControls"],
                    D: ["effects", "markers", "history"] },
          sizes: { a: 0.26, c: 0.24, d: 0.22, top: 0.58 } },
        { id: "vertical", name: qsTr("Vertical"),
          frames: { A: ["project", "source", "effectControls"], B: ["program"], C: ["graphics", "text", "effects"],
                    D: ["browser", "markers", "history"] },
          sizes: { a: 0.3, c: 0.3, d: 0.22, top: 0.62 } },
        { id: "learning", name: qsTr("Learning"),
          frames: { A: ["source", "effectControls", "info"], B: ["program"], C: [],
                    D: ["project", "effects", "history"] },
          sizes: { a: 0.38, c: 0, d: 0.26, top: 0.52 } },
        { id: "captions", name: qsTr("Captions and Graphics"),
          frames: { A: ["text", "source", "effectControls"], B: ["program"], C: ["graphics"],
                    D: ["project", "effects", "markers", "history"] },
          sizes: { a: 0.3, c: 0.24, d: 0.24, top: 0.56 } },
        { id: "textEditing", name: qsTr("Text-Based Editing"),
          frames: { A: ["text", "source"], B: ["program"], C: [],
                    D: ["project", "effects", "markers", "history"] },
          sizes: { a: 0.4, c: 0, d: 0.26, top: 0.58 } },
        { id: "review", name: qsTr("Review"),
          frames: { A: ["source"], B: ["program"], C: ["markers"],
                    D: ["project", "metadata", "history"] },
          sizes: { a: 0.3, c: 0.24, d: 0.26, top: 0.6 } },
        { id: "production", name: qsTr("Production"),
          frames: { A: ["project", "source", "effectControls"], B: ["program"], C: [],
                    D: ["browser", "markers", "history", "progress"] },
          sizes: { a: 0.38, c: 0, d: 0.3, top: 0.52 } },
        { id: "libraries", name: qsTr("Libraries"),
          frames: { A: ["source", "effectControls"], B: ["program"], C: ["templates", "graphics", "lumetri"],
                    D: ["project", "browser", "effects", "history"] },
          sizes: { a: 0.32, c: 0.26, d: 0.24, top: 0.55 } },
        { id: "metalogging", name: qsTr("Metalogging"),
          frames: { A: ["project"], B: ["source"], C: ["metadata"],
                    D: ["browser", "info", "markers"] },
          sizes: { a: 0.44, c: 0.26, d: 0.3, top: 0.6 } },
        { id: "allPanels", name: qsTr("All Panels"),
          frames: { A: ["source", "effectControls", "mixer", "clipMixer", "lumetri", "scopes", "metadata", "timecode", "colorManagement"],
                    B: ["program", "reference"], C: ["properties", "templates", "graphics", "sound", "text", "effects"],
                    D: ["project", "browser", "markers", "history", "info", "events", "progress"] },
          sizes: { a: 0.34, c: 0.22, d: 0.28, top: 0.52 } }
    ]
    property var workspaceOrder: []
    property var hiddenWorkspaces: []
    readonly property var orderedWorkspaces: {
        const all = builtInWorkspaces.concat(customWorkspaces)
        const rank = (w) => { const i = workspaceOrder.indexOf(w.id); return i < 0 ? workspaceOrder.length + all.indexOf(w) : i }
        return all.slice().sort((a, b) => rank(a) - rank(b))
    }
    readonly property var menuWorkspaces: orderedWorkspaces.filter(w => !hiddenWorkspaces.includes(w.id))
    function modeOf(id) {
        const w = builtInWorkspaces.concat(customWorkspaces).find(o => o.id === id)
        return w && w.mode === "color" ? "color" : "edit"
    }
    readonly property string workspaceMode: (customWorkspaces, modeOf(workspace))
    function modeWorkspaces(mode) { return menuWorkspaces.filter(w => (w.mode === "color" ? "color" : "edit") === mode) }
    function arrangeWorkspaces(order, hidden, keep) {
        const kept = customWorkspaces.filter(w => keep.includes(w.id))
        if (kept.length !== customWorkspaces.length) {
            customWorkspaces = kept
            prefs.set("workspaceCustom", JSON.stringify(customWorkspaces))
        }
        workspaceOrder = order.filter(id => builtInWorkspaces.some(w => w.id === id) || kept.some(w => w.id === id))
        hiddenWorkspaces = hidden.filter(id => workspaceOrder.includes(id))
        prefs.set("workspaceOrder", JSON.stringify(workspaceOrder))
        prefs.set("workspaceHidden", JSON.stringify(hiddenWorkspaces))
        if (!workspaceOrder.includes(workspace)) applyWorkspace("editing")
    }
    function projectWorkspace() {
        const w = copyLayout()
        const named = builtInWorkspaces.concat(customWorkspaces).find(o => o.id === workspace)
        return { id: workspace, name: named ? named.name : workspace, layout: w }
    }
    function adoptProjectWorkspace(saved) {
        if (!saved || !saved.layout || !saved.layout.frames) return false
        if (!builtInWorkspaces.concat(customWorkspaces).some(w => w.id === saved.id)) {
            const entry = JSON.parse(JSON.stringify(saved.layout))
            entry.id = saved.id
            entry.name = saved.name
            customWorkspaces = customWorkspaces.concat([entry])
            prefs.set("workspaceCustom", JSON.stringify(customWorkspaces))
        }
        applyWorkspace(saved.id)
        const next = JSON.parse(JSON.stringify(saved.layout))
        next.id = saved.id
        next.name = saved.name
        commit(next)
        layoutApplied()
        return true
    }
    property string workspace: "editing"
    property var layout: workspaceById("editing")
    property var customWorkspaces: []
    property var panelItems: ({})
    readonly property var _fontCache: ({ list: null })
    function fontFamilies() {
        if (!_fontCache.list) _fontCache.list = Qt.fontFamilies().filter(f => !f.startsWith("."))
        return _fontCache.list
    }
    property var recentSources: []
    property bool gangMonitors: false
    property Item panelPool: null
    property bool colorLatched: false
    property string colorHudKey: ""
    property string colorHudName: ""
    property real colorHudValue: 0
    property var colorHudMark: ({})
    property real colorScopeStamp: 0
    property var mainWindow: null
    property string dragPanel: ""
    property var dialogSizes: ({})
    property var selectedKeys: []
    readonly property var selectedKeySet: {
        const set = {}
        for (const k of selectedKeys) set[k.clipId + ":" + k.index + ":" + k.key + ":" + Math.round(k.frame)] = true
        return set
    }
    property var keyClipboard: []
    property bool keyClipboardBand: false
    property int selectedCaption: 0
    property var pickedCaptions: []
    onSelectedCaptionChanged: if (pickedCaptions.indexOf(selectedCaption) < 0) pickedCaptions = selectedCaption > 0 ? [selectedCaption] : []
    property bool trimMode: false
    property bool multicamView: false
    property bool comparisonView: false
    property string referenceFrame: ""
    property real referenceAt: -1
    property string trimKind: "roll"
    property string trimFrame: ""
    property var transitionClipboard: null
    property Item clipGrid: null
    property var gradeClipboard: null
    property var colorValueClipboard: null
    property var styleClipboard: null
    property string compareSource: ""
    property var colorClipRange: null
    property int compareClipId: 0
    property real compareMarkerFrame: -1
    property int compareOffset: 0
    property int compareSpan: 1
    function compareClip(id) {
        if (id > 0)
            startCompare("clip", id)
        else
            stopCompare()
    }
    function startCompare(source, arg) {
        if (source === "clip") {
            const c = timeline.clip(arg)
            if (!c || !c.clipId) return
            if (compareSource !== "clip" || compareClipId !== arg) compareOffset = 0
            compareClipId = arg
            compareSpan = Math.max(1, Math.round(c.length))
        } else if (source === "marker") {
            if (compareSource !== "marker" || compareMarkerFrame !== arg) compareOffset = 0
            compareMarkerFrame = arg
            const m = timeline.markers.find(x => x.frame === arg)
            compareSpan = Math.max(1, m && m.duration > 0 ? Math.round(m.duration) : 1)
        }
        compareSource = source
        applyCompare()
        program.compare = true
    }
    function applyCompare() {
        if (compareSource === "ungraded") {
            program.compareEffect = { grade: true }
        } else if (compareSource === "clip") {
            const c = timeline.clip(compareClipId)
            program.compareEffect = { only: compareClipId, frame: c.start + Math.min(compareOffset, compareSpan - 1), name: c.name || "" }
        } else if (compareSource === "marker") {
            const m = timeline.markers.find(x => x.frame === compareMarkerFrame)
            program.compareEffect = { frame: compareMarkerFrame + Math.min(compareOffset, compareSpan - 1), name: m ? (m.name || m.timecode) : "" }
        }
    }
    function setCompareOffset(frames) {
        compareOffset = Math.max(0, Math.min(compareSpan - 1, frames))
        applyCompare()
    }
    function stopCompare() {
        program.compare = false
        program.compareEffect = ({})
        compareSource = ""
        compareClipId = 0
    }
    function clearCompareReference() {
        compareMarkerFrame = -1
        if (compareSource === "marker") startCompare("ungraded", 0)
    }
    property var collab: null
    property var effectChainClipboard: null
    function largeTrimFrames() {
        const point = timeline.editPointAt(program.position)
        const ids = [point.outgoing, point.incoming].filter(id => id > 0)
        const audioOnly = ids.length > 0 && ids.every(id => !timeline.clipIsVideo(id))
        if (!audioOnly) return Math.max(1, prefs.trimLargeOffset)
        const seconds = timeline.audioDisplayFormat === "ms" ? prefs.trimAudioLargeOffset / 1000 : prefs.trimAudioLargeOffset / (timeline.sequenceSettings.audioRate || 48000)
        return Math.max(1, Math.ceil(seconds * timeline.fps - 1e-6))
    }
    property var selectedEdits: []
    function editMode(clipId, head) {
        const e = selectedEdits.find(e => e.clipId === clipId && e.head === head)
        return e ? e.mode : ""
    }
    function trimSelectedEdits(delta) {
        let done = false
        const seen = {}
        timeline.beginGesture()
        for (const e of selectedEdits) {
            const c = timeline.clip(e.clipId)
            if (c.start === undefined) continue
            const key = c.link + (e.head ? ":in" : ":out")
            if (timeline.linkedSelection && c.link !== 0 && seen[key]) continue
            seen[key] = true
            done = (e.mode === "roll" ? timeline.rollEdit(e.clipId, e.head, delta)
                                      : timeline.trimClip(e.clipId, e.head, delta, e.mode === "ripple")) || done
        }
        timeline.endGesture()
        return done
    }
    property var slipPreview: null
    function trimNudge(delta) {
        if (selectedEdits.length > 0) {
            trimSelectedEdits(delta)
            return
        }
        const point = timeline.editPointAt(program.position)
        if (!point.frame && point.frame !== 0) return
        if (timeline.trimEdit(point.outgoing, point.incoming, trimKind, delta)) program.seek(point.frame + (trimKind === "in" ? 0 : delta))
    }
    property var dynamicTrim: null
    function shuttleTrim(direction, slow) {
        if (direction === 0) {
            program.shuttle(0)
            return
        }
        if (!dynamicTrim) {
            const point = timeline.editPointAt(program.position)
            if (!point.frame && point.frame !== 0) {
                slow ? program.shuttleSlow(direction) : program.shuttle(direction)
                return
            }
            program.seek(point.frame)
            dynamicTrim = point
        }
        slow ? program.shuttleSlow(direction) : program.shuttle(direction)
    }
    function finishDynamicTrim() {
        const point = dynamicTrim
        if (!point) return
        dynamicTrim = null
        const edge = () => {
            const out = point.outgoing ? timeline.clip(point.outgoing) : null
            const inc = point.incoming ? timeline.clip(point.incoming) : null
            return out && out.clipId ? out.start + out.length : inc && inc.clipId ? inc.start : point.frame
        }
        let delta = Math.round(program.position - point.frame)
        if (delta !== 0 && !timeline.trimEdit(point.outgoing, point.incoming, trimKind, delta)) {
            let lo = 0, hi = Math.abs(delta)
            const sign = Math.sign(delta)
            while (hi - lo > 1) {
                const mid = Math.floor((lo + hi) / 2)
                if (timeline.canTrimEdit(point.outgoing, point.incoming, trimKind, sign * mid)) lo = mid
                else hi = mid
            }
            if (lo > 0) timeline.trimEdit(point.outgoing, point.incoming, trimKind, sign * lo)
        }
        program.seek(trimKind === "in" ? point.frame : edge())
    }
    readonly property Connections dynamicTrimWatch: Connections {
        target: program
        function onPlayingChanged() {
            if (!program.playing && ui.dynamicTrim)
                Qt.callLater(ui.finishDynamicTrim)
        }
    }
    onTrimModeChanged: if (!trimMode && dynamicTrim) { program.pause(); dynamicTrim = null }
    property bool captionTrack: false
    signal captionEditRequested(int id)
    signal trackFxRequested(int track, int slot)
    function openTrackFx(track, slot) { trackFxRequested(track, slot) }
    signal clipFxRequested(int clipId, int index)
    function openClipFx(clipId, index) { clipFxRequested(clipId, index) }
    function isKeySelected(clipId, index, key, frame) { return selectedKeySet[clipId + ":" + index + ":" + key + ":" + Math.round(frame)] === true }
    signal layoutApplied()
    signal bindCommandRequested(string command)
    function workspaceById(id) {
        const all = builtInWorkspaces.concat(customWorkspaces)
        const found = all.find(w => w.id === id) || builtInWorkspaces[0]
        return JSON.parse(JSON.stringify(found))
    }
    function panelTitle(id) {
        if (String(id).startsWith("bin:")) {
            mediaPool.bins
            const name = mediaPool.binName(Number(id.slice(4)))
            return prefs.generalProjectTabLabels ? qsTr("Bin: %1").arg(name) : name
        }
        switch (id) {
        case "source": return session.sourceName ? qsTr("Source: %1").arg(session.sourceName) : qsTr("Source: (no clips)")
        case "effectControls": return qsTr("Effect Controls")
        case "mixer": return qsTr("Audio Track Mixer: %1").arg(timeline.activeName)
        case "clipMixer": return qsTr("Audio Clip Mixer: %1").arg(timeline.activeName)
        case "lumetri": return qsTr("Lumetri Color")
        case "scopes": return qsTr("Lumetri Scopes")
        case "program": return qsTr("Program: %1").arg(timeline.activeName)
        case "project": {
            mediaPool.bins
            const ro = projectLock.readOnly || (mediaPool.viewState("projectPanel") || ({})).readOnly === true
            const title = prefs.generalProjectTabLabels ? qsTr("Project: %1").arg(project.title) : project.title
            return ro ? qsTr("%1 (Read Only)").arg(title) : title
        }
        case "effects": return qsTr("Effects")
        case "graphics": return qsTr("Essential Graphics")
        case "markers": return qsTr("Markers")
        case "history": return qsTr("History")
        case "text": return qsTr("Text")
        case "sound": return qsTr("Essential Sound")
        case "info": return qsTr("Info")
        case "search": return qsTr("Search")
        case "sequenceIndex": return qsTr("Sequence Index: %1").arg(timeline.activeName)
        case "metadata": return qsTr("Metadata")
        case "events": return qsTr("Events")
        case "progress": return qsTr("Progress")
        case "browser": return qsTr("Media Browser")
        case "reference": return qsTr("Reference: %1").arg(timeline.activeName)
        case "timecode": return qsTr("Timecode")
        case "properties": return qsTr("Properties")
        case "templates": return qsTr("Graphics Templates")
        case "colorManagement": return qsTr("Color Management")
        case "clipGrid": return qsTr("Clip Grid")
        case "audioAnalysis": return qsTr("Audio Analysis")
        case "stockAudio": return qsTr("Stock Audio")
        case "stockImages": return qsTr("Stock Images")
        case "gifs": return qsTr("GIFs")
        case "motion": return qsTr("Motion")
        case "imageEditor": return qsTr("Image Editor")
        case "production": return production.active ? qsTr("Production: %1").arg(production.name) : qsTr("Production")
        case "teamProject": return qsTr("Team Project")
        case "review": return qsTr("Review Notes")
        case "libraries": return qsTr("Libraries")
        }
        return id
    }
    property var panelFactories: ({})
    function ensurePanel(id) {
        if (!panelItems[id] && panelFactories[id] && panelPool) {
            const next = Object.assign({}, panelItems)
            next[id] = panelFactories[id].createObject(panelPool)
            panelItems = next
        }
        return panelItems[id] || null
    }
    property var binPanelFactory: null
    function ensureBinPanel(binId) {
        const id = "bin:" + binId
        if (!panelItems[id] && binPanelFactory) {
            const next = Object.assign({}, panelItems)
            next[id] = binPanelFactory(binId)
            panelItems = next
        }
        return id
    }
    function openBinPanel(binId, inWindow) {
        const id = ensureBinPanel(binId)
        if (frameOf(id) !== "")
            showPanel(id)
        else if (inWindow)
            undockPanel(id, { x: -1, y: -1, width: 520, height: 420 })
        else
            movePanel(id, frameOf("project") || "D", -1)
    }
    readonly property int dragThumb: 72
    property bool dragGrabbing: false
    function dragWithThumb(dragger, tile, still) {
        if (dragGrabbing) return
        const start = (url) => {
            dragGrabbing = false
            if (!still() || dragger.Drag.active) return
            dragger.Drag.imageSource = url
            dragger.Drag.active = true
        }
        const side = Math.max(tile.width, tile.height, 1)
        const size = Qt.size(Math.max(1, Math.round(dragThumb * tile.width / side)), Math.max(1, Math.round(dragThumb * tile.height / side)))
        dragGrabbing = tile.grabToImage((result) => start(result.url), size)
        if (!dragGrabbing) start("")
    }
    function defaultSlot(id) {
        return ["program", "reference", "imageEditor"].includes(id) ? "B" : ["source", "effectControls", "mixer", "clipMixer", "lumetri", "scopes", "timecode", "colorManagement", "audioAnalysis"].includes(id) ? "A" : id === "clipGrid" ? "C" : "D"
    }
    function frameOf(id) {
        for (const slot of Object.keys(layout.frames || {}))
            if ((layout.frames[slot] || []).includes(id)) return slot
        return ""
    }
    function isFloating(slot) { return String(slot).startsWith("F") }
    readonly property var floatingSlots: Object.keys(layout.frames || {}).filter(isFloating)
    function floatPanels(ids, geometry) {
        const list = ids.filter(id => id !== "")
        if (list.length === 0) return ""
        const slot = "F" + Date.now() + Math.floor(Math.random() * 1000)
        const next = copyLayout()
        for (const key of Object.keys(next.frames)) next.frames[key] = next.frames[key].filter(p => !list.includes(p))
        next.frames[slot] = list
        next.current = next.current || {}
        next.current[slot] = list[0]
        next.floating = next.floating || {}
        next.floating[slot] = geometry || { x: -1, y: -1, width: 480, height: 360 }
        if (list.includes(maximizedPanel)) maximizedPanel = ""
        commit(next)
        return slot
    }
    function undockPanel(id, geometry) { return floatPanels([id], geometry) }
    function undockGroup(slot, geometry) { return floatPanels((layout.frames[slot] || []).slice(), geometry) }
    function dockPanel(id) { movePanel(id, defaultSlot(id), -1) }
    function setFloatingGeometry(slot, geometry) {
        const old = (layout.floating || {})[slot]
        if (!layout.frames[slot] || (old && old.x === geometry.x && old.y === geometry.y && old.width === geometry.width && old.height === geometry.height))
            return
        const next = Object.assign({}, layout)
        next.floating = Object.assign({}, layout.floating || {})
        next.floating[slot] = geometry
        layout = next
        persistLater()
    }
    property var idleSteps: []
    function whenIdle(step) {
        idleSteps.push(step)
        if (!idleTimer.running) idleTimer.start()
    }
    property Timer idleTimer: Timer {
        interval: Ui.idleStarted ? 50 : 1500; repeat: true
        onTriggered: {
            Ui.idleStarted = true
            const step = Ui.idleSteps.shift()
            if (step) step()
            if (Ui.idleSteps.length === 0) stop()
        }
    }
    property bool idleStarted: false
    property Timer persistTimer: Timer {
        interval: 800
        onTriggered: Ui.persistLayout()
    }
    function persistLater() { persistTimer.restart() }
    function persistLayout() {
        if (typeof prefs === "undefined") return
        let saved = {}
        try { saved = JSON.parse(prefs.workspaceLayouts || "{}") } catch (e) {}
        saved[workspace] = layout
        prefs.set("workspaceLayouts", JSON.stringify(saved))
    }
    function closeFloating(slot) {
        if (!layout.frames[slot]) return
        const next = copyLayout()
        delete next.frames[slot]
        commit(next)
    }
    function splitFrame(slot, edge, id) {
        if (!id || !["left", "right", "top", "bottom"].includes(edge) || !(layout.frames || {})[slot]) return ""
        if (frameOf(id) === slot && layout.frames[slot].length === 1 && !(layout.splits || {})[slot]) return ""
        const from = frameOf(id)
        const next = copyLayout()
        if (from !== "") next.frames[from] = next.frames[from].filter(p => p !== id)
        const fresh = "S" + Date.now() + Math.floor(Math.random() * 1000)
        next.frames[fresh] = [id]
        next.current = next.current || {}
        next.current[fresh] = id
        next.splits = next.splits || {}
        const old = next.splits[slot]
        next.splits[slot] = { slot: fresh, edge: edge, size: 0.5 }
        if (old) next.splits[fresh] = old
        if (maximizedPanel === id) maximizedPanel = ""
        commit(next)
        activePanel = id
        layoutApplied()
        return fresh
    }
    function setSplitSize(slot, size) {
        const split = (layout.splits || {})[slot]
        if (!split || Math.abs(split.size - size) < 1e-4) return
        const next = copyLayout()
        next.splits[slot].size = Math.max(0.15, Math.min(0.85, size))
        commit(next)
    }
    function setStacked(slot, on) {
        const next = copyLayout()
        next.stacked = next.stacked || {}
        if (on)
            next.stacked[slot] = true
        else
            delete next.stacked[slot]
        commit(next)
        layoutApplied()
    }
    function collapseSplits(next) {
        const splits = next.splits || {}
        let changed = true
        while (changed) {
            changed = false
            for (const key of Object.keys(splits)) {
                const child = splits[key].slot
                if (!next.frames[key]) {
                    delete splits[key]
                    changed = true
                } else if (!next.frames[child]) {
                    delete splits[key]
                    changed = true
                } else if (next.frames[child].length === 0) {
                    if (splits[child])
                        splits[key] = splits[child]
                    else
                        delete splits[key]
                    delete splits[child]
                    delete next.frames[child]
                    changed = true
                } else if (next.frames[key].length === 0) {
                    next.frames[key] = next.frames[child]
                    next.current = next.current || {}
                    next.current[key] = (next.current || {})[child]
                    if (next.stacked && next.stacked[child]) next.stacked[key] = true
                    if (splits[child])
                        splits[key] = splits[child]
                    else
                        delete splits[key]
                    delete splits[child]
                    delete next.frames[child]
                    changed = true
                }
            }
        }
        const reachable = new Set(Object.values(splits).map(s => s.slot))
        for (const key of Object.keys(next.frames))
            if (String(key).startsWith("S") && !reachable.has(key)) {
                const orphan = next.frames[key]
                delete next.frames[key]
                if (orphan.length > 0) next.frames.D = (next.frames.D || []).concat(orphan)
            }
        if (next.stacked)
            for (const key of Object.keys(next.stacked))
                if (!next.frames[key]) delete next.stacked[key]
    }
    function commit(next) {
        if (next.splits || Object.keys(next.frames || {}).some(k => String(k).startsWith("S"))) collapseSplits(next)
        for (const key of Object.keys(next.frames || {}))
            if (isFloating(key) && next.frames[key].length === 0) delete next.frames[key]
        if (next.floating)
            for (const key of Object.keys(next.floating))
                if (!next.frames[key]) delete next.floating[key]
        layout = next
        if (typeof prefs === "undefined") return
        let saved = {}
        try { saved = JSON.parse(prefs.workspaceLayouts || "{}") } catch (e) {}
        saved[workspace] = next
        prefs.set("workspaceLayouts", JSON.stringify(saved))
    }
    function copyLayout() { return JSON.parse(JSON.stringify(layout)) }
    function currentOf(slot) {
        const list = layout.frames[slot] || []
        const wanted = (layout.current || {})[slot]
        return list.includes(wanted) ? wanted : (list[0] || "")
    }
    function setCurrent(slot, id) {
        if (currentOf(slot) === id) return
        const next = Object.assign({}, layout)
        next.current = Object.assign({}, layout.current || {})
        next.current[slot] = id
        layout = next
        persistLater()
    }
    function focusPanelSearch(id) {
        if (typeof prefs === "undefined" || prefs.generalFocusPanelSearch === false) return
        Qt.callLater(() => {
            const panel = ensurePanel(id)
            const find = (o) => {
                if (!o || o.visible === false) return null
                if (typeof o.placeholderText === "string" && /search/i.test(o.placeholderText + " " + (o.objectName || "")) && o.enabled !== false)
                    return o
                for (const c of Array.from(o.children || [])) {
                    const f = find(c)
                    if (f) return f
                }
                return null
            }
            const field = find(panel)
            if (field) {
                field.forceActiveFocus()
                if (field.selectAll) field.selectAll()
            }
        })
    }
    function showPanel(id) {
        if (id === "timeline") {
            activePanel = id
            if (maximizedPanel !== "" && maximizedPanel !== id) maximizedPanel = ""
            return
        }
        let slot = frameOf(id)
        if (slot === "") {
            slot = defaultSlot(id)
            const next = copyLayout()
            next.frames[slot].push(id)
            commit(next)
        }
        setCurrent(slot, id)
        activePanel = id
        if (maximizedPanel !== "" && maximizedPanel !== id) maximizedPanel = ""
    }
    function cyclePanel(step) {
        const extra = Object.keys(layout.frames || {}).filter(k => String(k).startsWith("S")).map(currentOf)
        const order = [currentOf("A"), currentOf("B"), currentOf("C")].concat(extra, ["timeline", currentOf("D")]).filter(p => p !== "")
        const at = order.indexOf(activePanel)
        const next = order[((at < 0 ? 0 : at + step) % order.length + order.length) % order.length]
        activePanel = next
        if (next === "program" || next === "source") activeMonitor = next
    }
    function movePanel(id, slot, index) {
        const from = frameOf(id)
        const next = copyLayout()
        if (from !== "") next.frames[from] = next.frames[from].filter(p => p !== id)
        const list = next.frames[slot] || []
        list.splice(index === undefined || index < 0 ? list.length : Math.min(index, list.length), 0, id)
        next.frames[slot] = list
        next.current = next.current || {}
        next.current[slot] = id
        commit(next)
        activePanel = id
    }
    function closePanel(id) {
        const from = frameOf(id)
        if (from === "") return
        const next = copyLayout()
        next.frames[from] = next.frames[from].filter(p => p !== id)
        commit(next)
        if (maximizedPanel === id) maximizedPanel = ""
    }
    function withoutTimelineTab(saved) {
        if (!Object.keys(saved.frames).some(k => (saved.frames[k] || []).includes("timeline"))) return saved
        const next = JSON.parse(JSON.stringify(saved))
        for (const k of Object.keys(next.frames)) next.frames[k] = (next.frames[k] || []).filter(p => p !== "timeline")
        return next
    }
    function applyWorkspace(id) {
        workspace = id
        let saved = {}
        try { saved = JSON.parse(typeof prefs !== "undefined" ? prefs.workspaceLayouts : "{}") } catch (e) {}
        layout = saved[id] && saved[id].frames ? withoutTimelineTab(saved[id]) : savedLayoutOf(id)
        maximizedPanel = ""
        if (typeof prefs !== "undefined") prefs.set("workspaceName", id)
        layoutApplied()
    }
    function savedLayoutOf(id) {
        let saved = {}
        try { saved = JSON.parse(typeof prefs !== "undefined" ? prefs.workspaceSaved || "{}" : "{}") } catch (e) {}
        return saved[id] && saved[id].frames ? withoutTimelineTab(saved[id]) : workspaceById(id)
    }
    function resetWorkspace() {
        let saved = {}
        try { saved = JSON.parse(prefs.workspaceLayouts || "{}") } catch (e) {}
        delete saved[workspace]
        prefs.set("workspaceLayouts", JSON.stringify(saved))
        layout = savedLayoutOf(workspace)
        maximizedPanel = ""
        layoutApplied()
    }
    function saveWorkspaceChanges(sizes) {
        const entry = copyLayout()
        if (sizes) entry.sizes = sizes
        const i = customWorkspaces.findIndex(w => w.id === workspace)
        if (i >= 0) {
            const list = customWorkspaces.slice()
            entry.id = list[i].id
            entry.name = list[i].name
            if (list[i].mode) entry.mode = list[i].mode
            list[i] = entry
            customWorkspaces = list
            prefs.set("workspaceCustom", JSON.stringify(customWorkspaces))
            return
        }
        let saved = {}
        try { saved = JSON.parse(prefs.workspaceSaved || "{}") } catch (e) {}
        saved[workspace] = entry
        prefs.set("workspaceSaved", JSON.stringify(saved))
    }
    function saveWorkspaceAs(name, sizes) {
        const id = "custom-" + Date.now()
        const entry = copyLayout()
        entry.id = id
        entry.name = name
        if (workspaceMode === "color")
            entry.mode = "color"
        else
            delete entry.mode
        if (sizes) entry.sizes = sizes
        customWorkspaces = customWorkspaces.concat([entry])
        prefs.set("workspaceCustom", JSON.stringify(customWorkspaces))
        applyWorkspace(id)
    }
    function workspaceFile(sizes) {
        const w = projectWorkspace()
        const layout = JSON.parse(JSON.stringify(w.layout))
        if (sizes) layout.sizes = sizes
        return { format: "a1edit-workspace", version: 1, name: w.name, layout: layout }
    }
    function importWorkspaceFile(data) {
        if (!data || data.format !== "a1edit-workspace" || !data.layout || !data.layout.frames) return false
        const entry = JSON.parse(JSON.stringify(data.layout))
        entry.id = "custom-" + Date.now()
        let name = String(data.name || "Imported")
        while (builtInWorkspaces.concat(customWorkspaces).some(w => w.name === name)) name += " " + qsTr("(Imported)")
        entry.name = name
        customWorkspaces = customWorkspaces.concat([entry])
        prefs.set("workspaceCustom", JSON.stringify(customWorkspaces))
        applyWorkspace(entry.id)
        return true
    }
    function deleteWorkspace(id) {
        customWorkspaces = customWorkspaces.filter(w => w.id !== id)
        prefs.set("workspaceCustom", JSON.stringify(customWorkspaces))
        if (workspace === id) applyWorkspace("editing")
    }
    function restoreWorkspaces() {
        try { customWorkspaces = JSON.parse(prefs.workspaceCustom || "[]") } catch (e) { customWorkspaces = [] }
        try { workspaceOrder = JSON.parse(prefs.workspaceOrder || "[]") } catch (e) { workspaceOrder = [] }
        try { hiddenWorkspaces = JSON.parse(prefs.workspaceHidden || "[]") } catch (e) { hiddenWorkspaces = [] }
        applyWorkspace(prefs.workspaceName || "editing")
    }
    property var events: []
    property int eventSerial: 0
    function logEvent(text) {
        events = [{ id: ++eventSerial, time: new Date().toLocaleTimeString(Qt.locale(), "HH:mm:ss"), text: text }].concat(events).slice(0, 500)
    }
    signal toast(string text)
    signal sourceTabRequested()
    function ixmlChannels(clipId, path, channels) {
        const names = mediaMeta.channelNames(path)
        if (!names || names.length === 0) return ""
        const c = channels !== undefined ? channels : (timeline.clip(clipId).channels || 0)
        if (c >= 64) return [names[2 * (c - 64)], names[2 * (c - 64) + 1]].filter(n => !!n).join(" + ")
        if (c >= 16) return names[c - 16] || ""
        if (c === 1 || c === 2) return names[c - 1] || ""
        return names.join(", ")
    }
    signal effectControlsRequested()
    signal leaderEditRequested(int id)
    signal markerEditRequested(real frame)
    signal clipMarkerEditRequested(int clipId, real frame)
    signal newBinRequested()
    signal findRequested()
    signal lookImported(string path)
    signal transitionGradientPicked(string path)
    signal projectViewRequested(bool list)
    signal projectViewModeRequested(string mode)
    signal freeformArrangeRequested(string how)
    signal buttonEditorRequested(string monitor)
    signal addGuideRequested()
    property var pickedEffect: null
    function editMarker(frame) { markerEditRequested(frame) }
    function markerNames() {
        return [qsTr("Green"), qsTr("Red"), qsTr("Purple"), qsTr("Orange"), qsTr("Yellow"), qsTr("White"), qsTr("Blue"), qsTr("Cyan")]
    }
    function player() { return activeMonitor === "source" ? source : program }
    function run(id) { if (registry) registry.run(id) }
    function commandLabel(id) { return registry ? registry.label(id) : id }
    function commandEnabled(id) { return registry ? registry.enabled(id) : true }
    function commandChecked(id) { const c = registry ? registry.byId[id] : null; return c && c.checked ? c.checked() : undefined }
    function showSourceTab() { sourceTabRequested() }
    function placeDragProxy(item, x, y) {
        if (!dragProxy || dragProxy.Drag.active) return
        const p = item.mapToItem(dragProxy.parent, x, y)
        dragProxy.x = p.x - dragProxy.width / 2
        dragProxy.y = p.y - dragProxy.height / 2
    }
    function followPointer(item, x, y) {
        if (!dragProxy || !dragProxy.Drag.active) return
        const p = item.mapToItem(dragProxy.parent, x, y)
        dragProxy.x = p.x - dragProxy.width / 2
        dragProxy.y = p.y - dragProxy.height / 2
    }
    function beginMediaDrag(item, keys) {
        dragMedia = item
        dragProxy.label = item.name
        dragProxy.Drag.keys = keys || ["a1edit/media"]
        dragProxy.Drag.active = true
    }
    function endMediaDrag() {
        if (dragProxy && dragProxy.Drag.active) dragProxy.Drag.drop()
        if (dragProxy) dragProxy.Drag.active = false
        dragMedia = null
        dropPreview = false
    }
    function cancelMediaDrag() {
        if (dragProxy) dragProxy.Drag.active = false
        dragMedia = null
        dropPreview = false
    }
}
