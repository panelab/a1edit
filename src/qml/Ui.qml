pragma Singleton
import QtQuick

// What the panels share: the timeline tool, which monitor and panel the
// keyboard talks to, the panel maximized with `~`, and the media being
// dragged out of the bin.
QtObject {
    id: ui
    property string tool: "select"
    // Clip-targeting matte and mask tools that should disarm when their clip is deleted.
    function isClipMaskTool(t) {
        return t === "matteInclude" || t === "matteExclude" || t === "objectMask"
               || t === "opacityEllipse" || t === "opacityRect" || t === "opacityPen"
               || String(t).startsWith("mask")
    }
    readonly property var colorSetups: [qsTr("Direct Rec. 709 (SDR)"), qsTr("Direct Rec. 2100 PQ (HDR)"),
                                        qsTr("Direct Rec. 2100 HLG (HDR)"), qsTr("Wide Gamut (Tone Mapped)")]
    readonly property var directSpaces: ["rec709", "rec2100pq", "rec2100hlg"]
    readonly property var outputCurves: ["inherit", "clip", "neutral", "filmic", "hue", "channel"]
    readonly property var outputCurveNames: [qsTr("Follow Media Settings"), qsTr("Clip"), qsTr("Max RGB"),
                                             qsTr("Filmic"), qsTr("Hue Preservation"), qsTr("By Channel")]
    function colorSetup(settings, index) {
        const next = Object.assign({}, settings)
        next.toneMappedOutput = index === 3
        next.workingColorSpace = next.toneMappedOutput ? "rec2100pq" : directSpaces[index]
        if (next.toneMappedOutput) {
            next.outputToneMapMethod = "neutral"
            next.outputGamutCompression = true
            next.inverseGraphics = true
        } else if (settings.toneMappedOutput) {
            next.inverseGraphics = false
            next.outputToneMapMethod = "inherit"
            next.outputGamutCompression = false
        }
        return next
    }
    // Menus open now (PMenu counts itself): the app's shortcuts wait.
    property int openMenus: 0
    // The context menu of text fields and areas (TextEditMenu.qml): one for
    // the whole app, made the first time a field is right-clicked, then
    // moved to whichever field asks (in any window). Made without a parent,
    // so it outlives the field it first opened on.
    property var textMenu: null
    function openTextMenu(field, position) {
        if (!textMenu)
            textMenu = Qt.createComponent("TextEditMenu.qml").createObject(null)
        textMenu.openFor(field, position)
    }
    // The window's device pixel ratio, read once (Main.qml): every Icon
    // attaching Screen itself hung thousands of connections on the screen,
    // and each one unloaded (a clip leaving the view) searched them all.
    property real devicePixelRatio: 2
    // Safe Margins in the Source Monitor, apart from the Program's.
    property bool safeMarginsSource: false
    // A clip edit in progress in the timeline (move, trim, ripple, roll,
    // slip, slide): its mode, the frames it has moved and the edit point,
    // for the Program Monitor's Timecode Overlay During Edit; null when none.
    property var editFeedback: null
    property bool snapping: true
    // Sequence > Selection Follows Playhead: the clips under the playhead on
    // the targeted tracks are picked as it moves.
    property bool selectionFollowsPlayhead: false
    property bool safeMargins: false
    // What a drag on the picked clip's picture does in the Program Monitor
    // (the chooser left of its transport, as Premiere's "Choose direct
    // manipulation"): "transform" moves, scales and turns it; "crop" drags
    // its Crop effect's edges.
    property string directManipulation: "transform"
    // The status bar's message while something is hovered or dragged;
    // empty shows what the current tool does.
    property string statusHint: ""
    // Lumetri heads-up display: the last color change and when it happened.
    property string colorHud: ""
    property real colorHudStamp: 0
    // Clip `id` at `frame` as the object panels bind to (timeline.clip()'s
    // shape), with each effect, param and string that didn't change since
    // `previous` kept as the object it was, and `previous` itself when
    // nothing changed. A binding handed the same object again doesn't fire,
    // so a drag on one value updates the controls of that value, not every
    // control of the clip. timeline.clipParts() sends only the texts that
    // changed: a drag step parses one param, not the clip.
    // A file URL as a local path, as QUrl::toLocalFile gives it:
    // file:///C:/x -> C:/x on Windows, file://host/share/x -> //host/share/x
    // (UNC), file:///home/x -> /home/x; anything else as it is.
    // A command's first key as the system writes it (⌘ on macOS), following
    // Keyboard Shortcuts: for tooltips and menu hints, never a literal.
    // The HotNumber being scrubbed, so Escape (the app-wide shortcut) can
    // take the value back and end the drag.
    property var scrubbing: null
    function keyText(id) {
        if (typeof keymap === "undefined" || !keymap)
            return ""
        keymap.revision
        return keymap.shortcutText(id)
    }
    // A local path as a file URL (each part percent-encoded, so "#" and "%"
    // in folder names survive; a Windows drive keeps its colon).
    function fileUrl(path) {
        const p = String(path).replace(/\\/g, "/")
        const parts = p.split("/").map((part, i) => i <= 1 && /^[A-Za-z]:$/.test(part) ? part : encodeURIComponent(part))
        return (p.startsWith("/") ? "file://" : "file:///") + parts.join("/")
    }
    // A picked Project item's file: a subclip (subclip://...) is its
    // media's path, a sequence none; anything else as it is.
    function mediaPathOf(key) {
        if (!key || key.startsWith("sequence://"))
            return ""
        if (key.startsWith("subclip://")) {
            const s = (mediaPool.subclips || []).find(x => x.key === key)
            return s ? s.path : ""
        }
        return key
    }
    function localPath(url) {
        const t = String(url)
        if (!t.startsWith("file:"))
            return t
        let rest = t.replace(/^file:/, "").replace(/^\/\/localhost\//i, "///")
        if (rest.startsWith("///"))
            rest = rest.slice(2)            // "/C:/x" or "/home/x"; "//host/share/x" stays
        rest = decodeURIComponent(rest)
        return /^\/[A-Za-z]:/.test(rest) ? rest.slice(1) : rest
    }
    // A playhead move changes the final numeric value in the sorted
    // parameter JSON. Reuse the keys only if all earlier fields still match.
    function readParam(text, before, param) {
        if (param && param.animated && before) {
            const marker = ',"value":'
            const at = text.lastIndexOf(marker)
            if (at >= 0 && before.lastIndexOf(marker) === at && text.slice(0, at) === before.slice(0, at)) {
                const tail = text.slice(at + marker.length, -1)
                const value = Number(tail)
                if (tail !== "" && isFinite(value))
                    return Object.assign({}, param, { value: value })
            }
        }
        return JSON.parse(text)
    }
    // The last few clips shared, by id: clicking back to a clip starts from
    // what it showed (its parts are compared, only changed ones parsed)
    // instead of reading every effect's every value again.
    property var sharedClips: ({})
    property var sharedOrder: []
    function shareClip(id, frame, previous) {
        if (id > 0 && (!previous || previous.__id !== id)) {
            const held = sharedClips[id]
            if (held)
                previous = held
        }
        const next = shareParts(id, frame, previous)
        if (id > 0 && next && next.__parts && sharedClips[id] !== next) {
            if (next.__id === undefined)
                Object.defineProperty(next, "__id", { value: id, enumerable: false })
            if (sharedClips[id] === undefined) {
                sharedOrder.push(id)
                if (sharedOrder.length > 8)
                    delete sharedClips[sharedOrder.shift()]
            }
            sharedClips[id] = next
        }
        return next
    }
    // shareParts() when numbers alone moved (a playhead step over keyframes,
    // a slider): only the effects they're in are looked at, not every part
    // of the clip. Null when anything else changed.
    function stepParts(previous, texts, got) {
        const at = got.at, moved = got.moved, places = previous && previous.__at
        if (!places || !moved || previous.__parts.length !== got.count || at[0] === 0)
            return null
        const effects = previous.effects.slice()
        let i = 0, e = null, moves = null
        for (let n = 0; n < at.length; ++n) {
            if (typeof moved[n] !== "number")
                return null
            while (i < places.length && at[n] > places[i][0] + places[i][1] + places[i][2]) {
                ++i
                e = null
            }
            const j = i < places.length ? at[n] - places[i][0] - 1 : -1
            if (j < 0 || j >= places[i][1])
                return null
            const o = previous.effects[i]
            if (!e) {
                e = Object.assign({}, o)
                e.params = o.params.slice()
                e.strings = o.strings.slice()
                moves = o.__base ? Object.assign({}, o.__moved) : {}
                Object.defineProperty(e, "__base", { value: o.__base || o, enumerable: false })
                Object.defineProperty(e, "__moved", { value: moves, enumerable: false })
                effects[i] = e
            }
            const prior = o.params[j]
            e.params[j] = Object.assign({}, prior, { value: moved[n] })
            moves[prior.key] = moved[n]
        }
        const next = Object.assign({}, previous)
        next.effects = effects
        Object.defineProperty(next, "__at", { value: places, enumerable: false })
        Object.defineProperty(next, "__parts", { value: texts, enumerable: false })
        return next
    }
    function shareParts(id, frame, previous) {
        const was = previous && previous.__parts
        const got = timeline.clipParts(id || 0, frame, was || [])
        const count = got.count
        let changed = !was || was.length !== count
        let texts = was
        // Parts whose value alone moved (clipParts' "moved"): part -> value.
        const hints = {}
        if (changed || got.at.length) {
            // Unsent parts are the texts held.
            texts = was ? was.slice(0, count) : []
            texts.length = count
            const at = got.at, sent = got.texts, moved = got.moved
            for (let i = 0; i < at.length; ++i) {
                texts[at[i]] = sent[i]
                if (moved && typeof moved[i] === "number")
                    hints[at[i]] = moved[i]
            }
            changed = true
        }
        if (!changed)
            return previous
        const stepped = stepParts(previous, texts, got)
        if (stepped)
            return stepped
        const kept = (i) => was && was[i] === texts[i]
        let next = {}
        if (texts.length) {
            // The clip's own values: the same subobjects (markers) when unchanged.
            next = kept(0) ? Object.assign({}, previous) : JSON.parse(texts[0])
            const old = previous && previous.effects || []
            const oldAt = previous && previous.__at || []
            const at = []
            next.effects = []
            let byType = null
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
                for (let j = k + 1; same && j < end; ++j)
                    same = kept(j)
                // After a reorder the header names a new index, but the
                // parameter and string texts can still match byte for byte.
                // Type only finds a candidate. Verify every part, including
                // keys, before sharing anything across positions.
                if (e && old.length && (!o || o.type !== e.type || !place)) {
                    if (!byType) {
                        byType = new Map()
                        for (let j = 0; j < old.length; ++j)
                            byType.set(old[j].type, j)
                    }
                    const from = byType.get(e.type)
                    const prev = oldAt[from]
                    if (prev && prev[1] === params && prev[2] === strings) {
                        let j = 1
                        while (j <= params + strings && texts[k + j] === was[prev[0] + j])
                            ++j
                        if (j > params + strings) {
                            e.params = old[from].params
                            e.strings = old[from].strings
                            next.effects.push(e)
                            at.push([k, params, strings])
                            k = end
                            continue
                        }
                    }
                }
                if (same) {
                    next.effects.push(o)
                } else {
                    // Only numbers moved (a playhead step over keys): noted
                    // on the effect as the one they moved from (__base) and
                    // the moved values by key (__moved), so Effect Controls
                    // can keep its rows and update just those numbers.
                    let moves = e === null && layout ? {} : null
                    if (e === null)
                        e = Object.assign({}, o)
                    e.params = new Array(params)
                    for (let j = 0; j < params; ++j) {
                        const part = k + 1 + j
                        if (layout && kept(part)) {
                            e.params[j] = o.params[j]
                            continue
                        }
                        const prior = layout && o.params[j]
                        const hint = hints[part]
                        if (prior && hint !== undefined) {
                            e.params[j] = Object.assign({}, prior, { value: hint })
                            if (moves)
                                moves[prior.key] = hint
                        } else {
                            e.params[j] = readParam(texts[part], layout && was[part], prior)
                            moves = null
                        }
                    }
                    e.strings = new Array(strings)
                    for (let j = 0; j < strings; ++j) {
                        const part = k + 1 + params + j
                        if (layout && kept(part)) {
                            e.strings[j] = o.strings[j]
                        } else {
                            e.strings[j] = JSON.parse(texts[part])
                            moves = null
                        }
                    }
                    if (moves) {
                        Object.defineProperty(e, "__base", { value: o.__base || o, enumerable: false })
                        Object.defineProperty(e, "__moved", { value: o.__base ? Object.assign({}, o.__moved, moves) : moves, enumerable: false })
                    }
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
    // `list`, or the array handed out under `key` last time when it holds
    // the same objects: a Repeater given a new array rebuilds every
    // delegate even when nothing in it changed.
    property var stableLists: ({})
    // A keyframed value at `frame` from [{frame, value}] (in frame order),
    // straight lines between keys and held past the ends; `fallback` with
    // no keys.
    function keyValueAt(keys, frame, fallback) {
        if (!keys || keys.length === 0)
            return fallback
        if (frame <= keys[0].frame)
            return keys[0].value
        for (let i = 1; i < keys.length; ++i)
            if (frame <= keys[i].frame) {
                const a = keys[i - 1], b = keys[i]
                return b.frame === a.frame ? b.value : a.value + (b.value - a.value) * (frame - a.frame) / (b.frame - a.frame)
            }
        return keys[keys.length - 1].value
    }
    function stable(key, list) {
        const was = stableLists[key]
        if (was && was.length === list.length && was.every((x, i) => x === list[i]))
            return was
        stableLists[key] = list
        return list
    }
    // Default transition length in frames (Preferences > Audio/Timeline),
    // whose unit may be seconds.
    function transitionFrames(video) {
        const value = Number(video ? prefs.timelineVideoTransitionFrames : prefs.audioTransitionFrames)
        const unit = video ? prefs.timelineVideoTransitionUnit : prefs.audioTransitionUnit
        return Math.max(1, Math.round(unit === "seconds" ? value * timeline.fps : value))
    }
    // Still Image Default Duration in frames (Preferences > Timeline),
    // given in seconds or frames.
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
    // What the Production panel should open up and pick out ({project,
    // media}), set before it's shown: the panel is made on first use.
    property var productionReveal: null
    property var projectSelection: []
    // Free Draw Bezier: the clip whose mask the Program Monitor is drawing
    // (clicks add points), or 0.
    property int maskDrawClip: 0
    // Whose mask the Program Monitor shows: the effect (index) last picked
    // in Effect Controls on that clip; otherwise the clip's Opacity.
    property int maskClip: 0
    property int maskEffect: -1
    // Which of that effect's masks (Mask (1), (2)...), and its keys:
    // mask 1 "maskX", mask 2 "mask2X" (effects::maskKey).
    property int maskSlot: 1
    // Mask adjustments after tracking: false Frame (this frame's key), true
    // Clip (every key moves by the same amount).
    property bool maskClipLevel: false
    // The Program Monitor's Pen has points down (it owns Enter and Escape).
    property bool penDrawing: false
    // A path being drawn in the Program Monitor (a mask's or the Pen's):
    // the points down so far and the ones taken back. Undo and Redo step
    // through these before the timeline's history: the path isn't an edit
    // until it is finished, so Undo used to reach past it and take back
    // whatever was done before the drawing began.
    property int drawnPoints: 0
    property int drawnUndone: 0
    signal drawUndo()
    signal drawRedo()
    function maskKey(slot, suffix) { return slot > 1 ? "mask" + slot + suffix : "mask" + suffix }
    readonly property int maxMasks: 4 // effects::kMaxMasks
    // The first mask number not in `used` (Timeline.masksOf), 0 when full.
    function freeMaskSlot(used) {
        for (let k = 1; k <= maxMasks; ++k)
            if (used.indexOf(k) < 0)
                return k
        return 0
    }
    // The Color panel (Main makes it), for the Program Monitor's mask tools.
    property var colorPanel: null
    // The templates a Browse list shows: by source (0 all, 1 built in, 2 my
    // templates, 3 local folders) and a search of names and descriptions.
    // Graphics Templates: by source and search (name, description and
    // keywords), sorted by name, date (newest first) or type, then name.
    function filterTemplates(all, query, source, sort) {
        const q = (query || "").trim().toLowerCase()
        const byName = (a, b) => a.name.localeCompare(b.name)
        return all.filter(t => (source === 0 || (source === 1 && t.builtIn) || (source === 2 && !t.builtIn && !t.folder) || (source === 3 && !!t.folder))
                               && (q === "" || (t.name + " " + (t.description || "") + " " + (t.keywords || []).join(" ")).toLowerCase().indexOf(q) >= 0))
                  .sort(sort === 1 ? (a, b) => (b.modified || 0) - (a.modified || 0) || byName(a, b)
                        : sort === 2 ? (a, b) => (a.type || 0) - (b.type || 0) || byName(a, b) : byName)
    }
    function pickMask(clipId, effect, slot) { maskClip = clipId; maskEffect = effect; maskSlot = slot || 1 }
    property int projectBin: 0 // the bin open in the Project panel; imports land there  // Project panel keys: media paths, sequence://id, bin:id
    property var dragMedia: null
    // Sequence markers picked on the Timeline's ruler (their frames): a
    // click picks one, Shift or Cmd adds; Delete clears them, the color
    // menu colors them all.
    property var pickedMarkers: []
    // The timeline is drawing the dragged media as a ghost clip, so the
    // drag label hides, as Premiere's does.
    property bool dropPreview: false
    // The transition picked on the timeline: { clipId, head }, plus multi-selection (#64).
    property var selectedTransition: null
    property var selectedTransitions: []
    // Source Monitor stream patch for Insert/Overwrite: 0 both, 1 video only, 2 audio only (#79).
    property int sourceStreamMode: 0
    // An empty span picked in a timeline lane ({track, row, start, end});
    // Delete ripple-deletes it, as in Premiere.
    property var selectedGap: null
    property Item dragProxy: null
    // Voice-over takes (preroll, countdown, postroll) and their settings
    // dialog, set by Main.
    property Item voiceOverRecorder: null
    // The active sequence is a Voice sequence (Window > Voice Editor): an
    // audio-only sequence recorded line by line, with the recording bar
    // over the timeline (VoiceBar.qml) and playback running on past its end.
    readonly property bool voiceActive: String(timeline.activeName).startsWith(qsTr("Voice"))
    property var voiceOverSettings: null
    property var transitionDialog: null
    // Looked up for every transition box; built once (and again when the
    // language changes), not on each call.
    function transitionName(type) { return transitionNames[type] || type }
    // Names and the Effects panel's order come from the app's one list of
    // transitions (transitions.cpp); the old one-way wipes and other kept
    // types aren't offered but still have names.
    readonly property var transitionInfo: {
        const names = {}, video = [], audio = []
        for (const t of timeline.transitionCatalog()) {
            names[t.type] = t.name
            if (t.listed)
                (t.video ? video : audio).push(t.type)
        }
        return { names: names, video: video, audio: audio }
    }
    readonly property var transitionNames: transitionInfo.names
    readonly property var videoTransitions: transitionInfo.video
    readonly property var audioTransitions: transitionInfo.audio
    property var registry: null

    // ---- Workspaces ----------------------------------------------------------------
    // Four frames hold the panels: A top left, B top middle, C top right
    // (shown only when it has panels) and D bottom left; the timeline, tools
    // and meters keep their places. A workspace says which panels sit in
    // which frame and how big the frames are; changes stick to the
    // workspace until it is reset, as in Premiere.
    readonly property var allPanels: ["source", "effectControls", "mixer", "clipMixer", "lumetri", "scopes", "program",
                                      "project", "effects", "graphics", "markers", "history", "text", "sound",
                                      "info", "metadata", "events", "progress", "browser", "reference", "timecode", "properties", "templates", "colorManagement", "audioAnalysis", "search",
                                      "stockAudio", "stockImages", "gifs", "sequenceIndex", "clipGrid"]
    readonly property var builtInWorkspaces: [
        { id: "editing", name: qsTr("Classic Editing"),
          frames: { A: ["source", "effectControls", "mixer", "lumetri", "scopes"], B: ["program"], C: [],
                    D: ["project", "browser", "effects", "sound", "graphics", "markers", "history", "text"] },
          sizes: { a: 0.42, c: 0, d: 0.25, top: 0.5 } },
        { id: "assembly", name: qsTr("Assembly"),
          frames: { A: ["project", "markers"], B: ["source", "effectControls", "mixer"], C: ["program"],
                    D: ["effects", "graphics", "history", "lumetri", "scopes"] },
          sizes: { a: 0.36, c: 0.34, d: 0.22, top: 0.55 } },
        // Premiere 26's Color mode: the Program Monitor over the Color
        // panel (Main puts it where the timeline goes), the clip's panels
        // on the right.
        // Premiere 27's Color Mode layout: Color Management on the left,
        // the Color Monitor in the middle, the Clip Grid (and the clip's
        // panels) on the right, the Color Controls and the tools along the
        // bottom. Color workspaces (mode "color") are listed under the
        // Color tab, the rest under Edit.
        { id: "color", name: qsTr("Color"), mode: "color",
          frames: { A: ["colorManagement", "scopes"], B: ["program"], C: ["clipGrid", "properties", "effectControls", "lumetri", "project"],
                    D: ["source", "effects", "markers", "history", "mixer", "graphics"] },
          sizes: { a: 0.2, c: 0.25, d: 0.24, top: 0.68 } },
        // The same with the Video Scopes beside the monitor, for checking levels.
        { id: "colorScopes", name: qsTr("Color Scopes"), mode: "color",
          frames: { A: ["scopes", "colorManagement"], B: ["program"], C: ["clipGrid", "properties", "effectControls", "lumetri", "project"],
                    D: ["source", "effects", "markers", "history", "mixer", "graphics"] },
          sizes: { a: 0.3, c: 0.22, d: 0.24, top: 0.64 } },
        { id: "effects", name: qsTr("Effects"),
          frames: { A: ["effectControls", "source", "mixer", "lumetri", "scopes"], B: ["program"], C: ["effects", "sound", "graphics"],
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
        // The rest of Premiere 25's list, after the six the old shortcuts knew.
        { id: "essentials", name: qsTr("Essentials"),
          frames: { A: ["source", "effectControls", "properties", "mixer", "metadata"], B: ["program"], C: [],
                    D: ["project", "browser", "effects", "sound", "markers", "history", "info"] },
          sizes: { a: 0.4, c: 0, d: 0.28, top: 0.52 } },
        // Starter (24.x): the first-run layout, a big Program Monitor with
        // the Project panel and Properties beside it.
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
        // Production: several projects open side by side (Window > Projects),
        // their bins and the media browser to hand.
        { id: "production", name: qsTr("Production"),
          frames: { A: ["project", "source", "effectControls"], B: ["program"], C: [],
                    D: ["browser", "markers", "history", "progress"] },
          sizes: { a: 0.38, c: 0, d: 0.3, top: 0.52 } },
        // Libraries: what Premiere shows next to its Creative Cloud Libraries
        // panel; the template and look collections stand in for it here.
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
    // Edit Workspaces: the menu's order and the ones it leaves out, as ids.
    property var workspaceOrder: []
    property var hiddenWorkspaces: []
    readonly property var orderedWorkspaces: {
        const all = builtInWorkspaces.concat(customWorkspaces)
        const rank = (w) => { const i = workspaceOrder.indexOf(w.id); return i < 0 ? workspaceOrder.length + all.indexOf(w) : i }
        return all.slice().sort((a, b) => rank(a) - rank(b))
    }
    readonly property var menuWorkspaces: orderedWorkspaces.filter(w => !hiddenWorkspaces.includes(w.id))
    // Each mode's own list: Color workspaces under the Color tab, the
    // others under Edit; and the mode of the workspace on screen.
    function modeOf(id) {
        const w = builtInWorkspaces.concat(customWorkspaces).find(o => o.id === id)
        return w && w.mode === "color" ? "color" : "edit"
    }
    readonly property string workspaceMode: (customWorkspaces, modeOf(workspace))
    function modeWorkspaces(mode) { return menuWorkspaces.filter(w => (w.mode === "color" ? "color" : "edit") === mode) }
    // Saves an arrangement from the dialog; custom ones left out of `keep` go.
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
        if (!workspaceOrder.includes(workspace))
            applyWorkspace("editing")
    }
    // Import Workspace from Projects: a project remembers the workspace it
    // was saved with, and opening it brings that back when this is on.
    function projectWorkspace() {
        const w = copyLayout()
        const named = builtInWorkspaces.concat(customWorkspaces).find(o => o.id === workspace)
        return { id: workspace, name: named ? named.name : workspace, layout: w }
    }
    function adoptProjectWorkspace(saved) {
        if (!saved || !saved.layout || !saved.layout.frames)
            return false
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
    property var panelItems: ({})   // panel id -> its one Item, registered by Main
    // The installed font families, read once (Qt.fontFamilies() builds a
    // list of hundreds each call), without the system's hidden ones
    // (".Apple Color Emoji UI", ".SF NS"...) that can't be picked by name.
    // Stored in a plain JS holder so filling it on first access never writes
    // a notifying QML property inside a dependent binding (#118).
    readonly property var _fontCache: ({ list: null })
    function fontFamilies() {
        if (!_fontCache.list)
            _fontCache.list = Qt.fontFamilies().filter(f => !f.startsWith("."))
        return _fontCache.list
    }
    // The Source monitor's recent clips, newest first (its menu lists them).
    property var recentSources: []
    // Gang Source and Program (monitor menu).
    property bool gangMonitors: false
    property Item panelPool: null   // where panels wait while no frame shows them
    property bool colorLatched: false
    property string colorHudKey: ""    // Color Mode's HUD: the control being adjusted
    // Color Mode's HUD: the control's name and number, shown in its corner,
    // and what it marks on the scope: {kind: "level", level, label} (a line
    // on waveforms: the Pivot, the Black floor) or {kind: "hue", hue,
    // amount} (a marker on vectorscopes: the Color Shift swatch, the
    // Temperature, Tint or Balance push), or {} for nothing.
    property string colorHudName: ""
    property real colorHudValue: 0
    property var colorHudMark: ({})
    property real colorScopeStamp: 0 // a Color Controls dial is latched and owns the keys
    property var mainWindow: null  // the app's window, for dialogs whose panel waits in the pool
    property string dragPanel: ""   // the tab being dragged to another frame
    // Keyframes picked in Effect Controls: [{clipId, index, type, key, frame, value, interpolation}],
    // and the last ones copied: [{type, index, key, offset, value, interpolation}].
    property var dialogSizes: ({}) // resizable dialogs' last sizes, by title (PDialog)
    property var selectedKeys: []
    // The same as a lookup ("clip:index:key:frame"), made once per change:
    // every key dot asks isKeySelected, which scanned the whole list.
    readonly property var selectedKeySet: {
        const set = {}
        for (const k of selectedKeys)
            set[k.clipId + ":" + k.index + ":" + k.key + ":" + Math.round(k.frame)] = true
        return set
    }
    // The properties ("clip:index:key") and effects ("clip:index") with a
    // picked key, as one text each: a row or block whose answer stays the
    // same doesn't notify, so its key dots don't ask again on every change
    // of the selection (every dot of a heavy clip re-ran per key move).
    readonly property var selectedKeyOwners: {
        const set = {}
        for (const k of selectedKeys) {
            set[k.clipId + ":" + k.index + ":" + k.key] = true
            set[k.clipId + ":" + k.index] = true
        }
        return set
    }
    function hasSelectedKeys(clipId, index, key) {
        return selectedKeyOwners[key === undefined ? clipId + ":" + index : clipId + ":" + index + ":" + key] === true
    }
    property var keyClipboard: []
    // Whether the key clipboard came from the Timeline's bands (Paste there).
    property bool keyClipboardBand: false
    property int selectedCaption: 0      // a caption picked in the timeline
    // Captions picked in the Text panel (Shift/Ctrl-click), for Merge and
    // Shift; the last picked is selectedCaption.
    property var pickedCaptions: []
    onSelectedCaptionChanged: if (pickedCaptions.indexOf(selectedCaption) < 0) pickedCaptions = selectedCaption > 0 ? [selectedCaption] : []
    // Trim mode in the Program Monitor (Shift+T), and what a nudge trims:
    // "roll", "out" (ripple the outgoing clip) or "in" (ripple the incoming).
    property bool trimMode: false
    property bool multicamView: false   // the Program Monitor's camera grid
    property bool comparisonView: false // a reference frame beside the program
    property string referenceFrame: ""  // its image, saved from the program
    property real referenceAt: -1
    property string trimKind: "roll"
    // The frame a timeline edge trim lands on, shown alone in the Program
    // Monitor when Composite Preview During Trim is off.
    property string trimFrame: ""
    // A cut or copied transition: { video, type, frames }.
    property var transitionClipboard: null
    // Color Mode: the Clip Grid and Color panel (set by them), the copied
    // grade (Timeline.copyGrade) and the copied single control or zone
    // ({values, label}).
    property Item clipGrid: null
    property var gradeClipboard: null
    property var colorValueClipboard: null
    // Copied Style Modules ({modules, values, lookPath}).
    property var styleClipboard: null
    // Color Mode's comparison on the Program Monitor (Player::compare):
    // "ungraded" the original, "clip" another clip (compareClipId), "marker"
    // a Color Reference marker's frame; "" the Before/After of effects.
    // compareOffset scrubs the reference within compareSpan frames.
    property string compareSource: ""
    property var colorClipRange: null // Color Monitor's Clip mode: {start, end} of the current clip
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
            if (!c || !c.clipId)
                return
            if (compareSource !== "clip" || compareClipId !== arg)
                compareOffset = 0
            compareClipId = arg
            compareSpan = Math.max(1, Math.round(c.length))
        } else if (source === "marker") {
            if (compareSource !== "marker" || compareMarkerFrame !== arg)
                compareOffset = 0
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
        if (compareSource === "marker")
            startCompare("ungraded", 0)
    }
    // Productions, Team Projects, review notes and libraries (CollabCommands):
    // its file choosers and prompts, for their panels.
    property var collab: null
    // A copied audio effect chain (Timeline effect JSON), for mixer inserts and clips.
    property var effectChainClipboard: null
    // Trim Forward/Backward Many: Preferences > Trim > Large Trim Offset,
    // or for an edit between audio clips the Audio Large Trim Offset (audio
    // samples or milliseconds, per Project Settings > Audio Display Format),
    // rounded up to whole frames since clips sit on frame boundaries.
    function largeTrimFrames() {
        const point = timeline.editPointAt(program.position)
        const ids = [point.outgoing, point.incoming].filter(id => id > 0)
        const audioOnly = ids.length > 0 && ids.every(id => !timeline.clipIsVideo(id))
        if (!audioOnly)
            return Math.max(1, prefs.trimLargeOffset)
        const seconds = timeline.audioDisplayFormat === "ms" ? prefs.trimAudioLargeOffset / 1000 : prefs.trimAudioLargeOffset / (timeline.sequenceSettings.audioRate || 48000)
        return Math.max(1, Math.ceil(seconds * timeline.fps - 1e-6))
    }
    // Edit points picked in the timeline with the Selection tool:
    // [{clipId, head, mode}], mode "trim" (red bracket), "ripple" (yellow)
    // or "roll". Trim nudges and edge drags trim all of them.
    property var selectedEdits: []
    function editMode(clipId, head) {
        const e = selectedEdits.find(e => e.clipId === clipId && e.head === head)
        return e ? e.mode : ""
    }
    // Trims every picked edit point by `delta` frames, as one undo step.
    function trimSelectedEdits(delta) {
        let done = false
        // With linked selection a trim carries the linked clip along, so
        // a picked pair trims once.
        const seen = {}
        timeline.beginGesture()
        for (const e of selectedEdits) {
            const c = timeline.clip(e.clipId)
            if (c.start === undefined)
                continue
            const key = c.link + (e.head ? ":in" : ":out")
            if (timeline.linkedSelection && c.link !== 0 && seen[key])
                continue
            seen[key] = true
            done = (e.mode === "roll" ? timeline.rollEdit(e.clipId, e.head, delta)
                                      : timeline.trimClip(e.clipId, e.head, delta, e.mode === "ripple")) || done
        }
        timeline.endGesture()
        return done
    }
    // While the Slip or Slide tool drags a clip, the Program Monitor's
    // four-up: { clipId, frames, slide }.
    property var slipPreview: null
    function trimNudge(delta) {
        if (selectedEdits.length > 0) {
            trimSelectedEdits(delta)
            return
        }
        const point = timeline.editPointAt(program.position)
        if (!point.frame && point.frame !== 0)
            return
        if (timeline.trimEdit(point.outgoing, point.incoming, trimKind, delta))
            program.seek(point.frame + (trimKind === "in" ? 0 : delta))
    }
    // Dynamic trimming: in Trim mode, J and L play from the edit point and
    // K (or any stop) moves the edit to where playback stopped.
    property var dynamicTrim: null // the edit point being trimmed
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
        if (!point)
            return
        dynamicTrim = null
        // Played past what the media allows: the edit goes as far as it
        // can, and the playhead lands on where it went.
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
            if (lo > 0)
                timeline.trimEdit(point.outgoing, point.incoming, trimKind, sign * lo)
        }
        program.seek(trimKind === "in" ? point.frame : edge())
    }
    readonly property Connections dynamicTrimWatch: Connections {
        target: program
        function onPlayingChanged() {
            // Once the stop has settled (the player's last frame lands).
            if (!program.playing && ui.dynamicTrim)
                Qt.callLater(ui.finishDynamicTrim)
        }
    }
    onTrimModeChanged: if (!trimMode && dynamicTrim) { program.pause(); dynamicTrim = null }
    property bool captionTrack: false    // show the caption track before any caption exists
    signal captionEditRequested(int id)
    signal trackFxRequested(int track, int slot)
    function openTrackFx(track, slot) { trackFxRequested(track, slot) }
    signal clipFxRequested(int clipId, int index) // an audio clip effect's Custom Setup
    function openClipFx(clipId, index) { clipFxRequested(clipId, index) }
    function isKeySelected(clipId, index, key, frame) {
        return selectedKeySet[clipId + ":" + index + ":" + key + ":" + Math.round(frame)] === true
    }
    signal layoutApplied()
    // A menu row right-clicked: open Keyboard Shortcuts on its command.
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
        case "lumetri": return qsTr("Color Studio")
        case "scopes": return qsTr("Video Scopes")
        case "program": return qsTr("Program: %1").arg(timeline.activeName)
        case "project": {
            // Read-only shows on the tab, as Premiere's lock state does.
            mediaPool.bins
            const ro = projectLock.readOnly || (mediaPool.viewState("projectPanel") || ({})).readOnly === true
            const title = prefs.generalProjectTabLabels ? qsTr("Project: %1").arg(project.title) : project.title
            return ro ? qsTr("%1 (Read Only)").arg(title) : title
        }
        case "effects": return qsTr("Effects")
        case "graphics": return qsTr("Graphics Studio")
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
    // Panels made the first time a frame shows them, not at startup (id ->
    // Component, from Main): rarely opened ones whose Items nothing else
    // reads. Each took its share of the 37 panels built in engine.load().
    property var panelFactories: ({})
    // The panel's Item, made now when it is a lazy one not made yet; null
    // for an id with neither.
    function ensurePanel(id) {
        if (!panelItems[id] && panelFactories[id] && panelPool) {
            const next = Object.assign({}, panelItems)
            next[id] = panelFactories[id].createObject(panelPool)
            panelItems = next
        }
        return panelItems[id] || null
    }
    // Bins opened in a tab or window of their own (Preferences > General >
    // Bins): a Project panel for that bin, made by Main on request.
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
    // ---- Dragging a tile out of a media grid -----------------------------------------
    // What follows the pointer is a small picture of the tile, held by its
    // middle: the thumbnail's own file as the drag image came out at its full
    // size (hundreds of pixels across, covering what it was being dropped on).
    readonly property int dragThumb: 72
    property bool dragGrabbing: false
    function dragWithThumb(dragger, tile, still) {
        if (dragGrabbing)
            return
        const start = (url) => {
            dragGrabbing = false
            if (!still() || dragger.Drag.active)
                return
            dragger.Drag.imageSource = url
            dragger.Drag.active = true
        }
        const side = Math.max(tile.width, tile.height, 1)
        const size = Qt.size(Math.max(1, Math.round(dragThumb * tile.width / side)), Math.max(1, Math.round(dragThumb * tile.height / side)))
        dragGrabbing = tile.grabToImage((result) => start(result.url), size)
        if (!dragGrabbing)
            start("")
    }
    function defaultSlot(id) {
        return ["program", "reference", "imageEditor"].includes(id) ? "B" : ["source", "effectControls", "mixer", "clipMixer", "lumetri", "scopes", "timecode", "colorManagement", "audioAnalysis"].includes(id) ? "A" : id === "clipGrid" ? "C" : "D"
    }
    function frameOf(id) {
        for (const slot of Object.keys(layout.frames || {}))
            if ((layout.frames[slot] || []).includes(id))
                return slot
        return ""
    }
    // ---- Floating panels --------------------------------------------------------------
    // Undocked panels live in their own windows, one per "F…" slot of the
    // layout, with the window's place and size in layout.floating.
    function isFloating(slot) { return String(slot).startsWith("F") }
    readonly property var floatingSlots: Object.keys(layout.frames || {}).filter(isFloating)
    function floatPanels(ids, geometry) {
        const list = ids.filter(id => id !== "")
        if (list.length === 0)
            return ""
        const slot = "F" + Date.now() + Math.floor(Math.random() * 1000)
        const next = copyLayout()
        for (const key of Object.keys(next.frames))
            next.frames[key] = next.frames[key].filter(p => !list.includes(p))
        next.frames[slot] = list
        next.current = next.current || {}
        next.current[slot] = list[0]
        next.floating = next.floating || {}
        next.floating[slot] = geometry || { x: -1, y: -1, width: 480, height: 360 }
        if (list.includes(maximizedPanel))
            maximizedPanel = ""
        commit(next)
        return slot
    }
    function undockPanel(id, geometry) { return floatPanels([id], geometry) }
    function undockGroup(slot, geometry) { return floatPanels((layout.frames[slot] || []).slice(), geometry) }
    // Docks a floating panel back in the frame it normally lives in.
    function dockPanel(id) {
        const g = (layout.floating || {})[frameOf(id)]
        if (id === "program" && g && g.returnSlot && layout.frames[g.returnSlot] && !isFloating(g.returnSlot))
            movePanel(id, g.returnSlot, g.returnIndex)
        else
            movePanel(id, defaultSlot(id), -1)
    }
    readonly property bool programFloating: isFloating(frameOf("program"))
    function toggleProgramWindow(editorScreen) {
        maximizedPanel = ""
        if (programFloating) {
            dockPanel("program")
        } else {
            const from = frameOf("program")
            const screens = Qt.application.screens
            const others = screens.filter(s => s !== editorScreen)
            const target = others.find(s => s.name === prefs.transmitScreen) || others[0] || editorScreen
            const fraction = target === editorScreen ? 0.62 : 0.86
            const w = Math.round(Math.min(target.width * fraction, (target.height * fraction - 110) * 16 / 9))
            const h = Math.round(w * 9 / 16 + 110)
            undockPanel("program", {
                x: Math.round(target.virtualX + (target.width - w) / 2),
                y: Math.round(target.virtualY + (target.height - h) / 2),
                width: w, height: h, returnSlot: from || defaultSlot("program"),
                returnIndex: (layout.frames[from] || []).indexOf("program")
            })
        }
        activeMonitor = "program"
        activePanel = "program"
    }
    // A window's place changes nothing about the docked frames: the layout
    // is copied shallowly (no deep clone) and saved a moment later, not on
    // every pause in a drag.
    function setFloatingGeometry(slot, geometry) {
        const old = (layout.floating || {})[slot]
        if (!layout.frames[slot] || (old && old.x === geometry.x && old.y === geometry.y && old.width === geometry.width && old.height === geometry.height))
            return
        const next = Object.assign({}, layout)
        next.floating = Object.assign({}, layout.floating || {})
        next.floating[slot] = Object.assign({}, old, geometry)
        layout = next
        persistLater()
    }
    // Work a first use would otherwise do while the user waits (a menu's
    // first opening), done once the app has settled after startup: one
    // short step (a few ms) per tick, so nothing the user does waits behind
    // it. The timer stops once the queue is empty: idle stays idle.
    property var idleSteps: []
    function whenIdle(step) {
        idleSteps.push(step)
        if (!idleTimer.running)
            idleTimer.start()
    }
    property Timer idleTimer: Timer {
        // The first step a moment after startup; then one per tick.
        interval: Ui.idleStarted ? 50 : 1500
        repeat: true
        onTriggered: {
            Ui.idleStarted = true
            const step = Ui.idleSteps.shift()
            if (step)
                step()
            if (Ui.idleSteps.length === 0)
                stop()
        }
    }
    property bool idleStarted: false
    property Timer persistTimer: Timer {
        interval: 800
        onTriggered: Ui.persistLayout()
    }
    function persistLater() { persistTimer.restart() }
    function persistLayout() {
        if (typeof prefs === "undefined")
            return
        let saved = {}
        try { saved = JSON.parse(prefs.workspaceLayouts || "{}") } catch (e) {}
        saved[workspace] = layout
        prefs.set("workspaceLayouts", JSON.stringify(saved))
    }
    // Closing a floating window closes its panels, as in Premiere.
    function closeFloating(slot) {
        if (!layout.frames[slot])
            return
        const next = copyLayout()
        delete next.frames[slot]
        commit(next)
    }
    // ---- Docking zones and stacked groups ------------------------------------------
    // Dropping a tab on a frame's edge splits it: the panel docks in a new
    // frame on that side ("S…" slots, layout.splits[slot] = {slot, edge,
    // size}). A frame already split hands its old neighbour to the new one.
    function splitFrame(slot, edge, id) {
        if (!id || !["left", "right", "top", "bottom"].includes(edge) || !(layout.frames || {})[slot])
            return ""
        // A frame's only panel dropped on its own edge has nowhere to split from.
        if (frameOf(id) === slot && layout.frames[slot].length === 1 && !(layout.splits || {})[slot])
            return ""
        const from = frameOf(id)
        const next = copyLayout()
        if (from !== "")
            next.frames[from] = next.frames[from].filter(p => p !== id)
        const fresh = "S" + Date.now() + Math.floor(Math.random() * 1000)
        next.frames[fresh] = [id]
        next.current = next.current || {}
        next.current[fresh] = id
        next.splits = next.splits || {}
        const old = next.splits[slot]
        next.splits[slot] = { slot: fresh, edge: edge, size: 0.5 }
        if (old)
            next.splits[fresh] = old
        if (maximizedPanel === id)
            maximizedPanel = ""
        commit(next)
        activePanel = id
        layoutApplied()
        return fresh
    }
    function setSplitSize(slot, size) {
        const split = (layout.splits || {})[slot]
        if (!split || Math.abs(split.size - size) < 1e-4)
            return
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
    // An emptied split frame closes: its own split, if any, takes its place.
    // An emptied main frame (A to D) takes the panels of the one split off it.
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
                    if (next.stacked && next.stacked[child])
                        next.stacked[key] = true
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
        // Split frames nothing points to any more go.
        const reachable = new Set(Object.values(splits).map(s => s.slot))
        for (const key of Object.keys(next.frames))
            if (String(key).startsWith("S") && !reachable.has(key)) {
                const orphan = next.frames[key]
                delete next.frames[key]
                if (orphan.length > 0)
                    next.frames.D = (next.frames.D || []).concat(orphan)
            }
        if (next.stacked)
            for (const key of Object.keys(next.stacked))
                if (!next.frames[key])
                    delete next.stacked[key]
    }
    // Each change makes a new object so bindings see it, then saves. Empty
    // floating windows go away.
    function commit(next) {
        if (next.splits || Object.keys(next.frames || {}).some(k => String(k).startsWith("S")))
            collapseSplits(next)
        for (const key of Object.keys(next.frames || {}))
            if (isFloating(key) && next.frames[key].length === 0)
                delete next.frames[key]
        if (next.floating)
            for (const key of Object.keys(next.floating))
                if (!next.frames[key])
                    delete next.floating[key]
        layout = next
        if (typeof prefs === "undefined")
            return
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
    // A tab click: a shallow copy with the new current tab, saved a moment
    // later (it deep-copied the whole layout and wrote the settings on
    // every click and every Shift+number).
    function setCurrent(slot, id) {
        if (currentOf(slot) === id)
            return
        const next = Object.assign({}, layout)
        next.current = Object.assign({}, layout.current || {})
        next.current[slot] = id
        layout = next
        persistLater()
    }
    // A panel opened from its shortcut (Window > Effects, Shift+7...): its
    // search field takes the keyboard, text selected, so typing searches
    // straight away (Preferences > General, on by default). A panel with
    // no search field is left as it is.
    function focusPanelSearch(id) {
        if (typeof prefs === "undefined" || prefs.generalFocusPanelSearch === false)
            return
        Qt.callLater(() => {
            const panel = ensurePanel(id)
            const find = (o) => {
                if (!o || o.visible === false)
                    return null
                if (typeof o.placeholderText === "string" && /search/i.test(o.placeholderText + " " + (o.objectName || "")) && o.enabled !== false)
                    return o
                for (const c of Array.from(o.children || [])) {
                    const f = find(c)
                    if (f)
                        return f
                }
                return null
            }
            const field = find(panel)
            if (field) {
                field.forceActiveFocus()
                if (field.selectAll)
                    field.selectAll()
            }
        })
    }
    function showPanel(id) {
        // The timeline has its own place below the frames, never a tab:
        // adding it to a frame made an empty "timeline" tab.
        if (id !== "timeline" && frameOf(id) === "") {
            // Color has no bottom-left frame: its panels open on the right.
            const slot = defaultSlot(id) === "D" && workspaceMode === "color" ? "C" : defaultSlot(id)
            const next = copyLayout()
            next.frames[slot] = (next.frames[slot] || []).concat([id])
            commit(next)
        }
        // From a key or the Window menu it takes the keyboard; from code
        // (a panel revealed as a side effect) only when nothing has it.
        activatePanel(id, commandRunning ? "take" : "soft")
    }
    // Ctrl+Shift+. and Ctrl+Shift+,: the panels in front of each frame, in
    // reading order with the timeline after the top row. Ones the
    // workspace hides (the timeline in Color) are skipped; one behind a
    // maximized panel comes back into view.
    function cyclePanel(step) {
        const extra = Object.keys(layout.frames || {}).filter(k => String(k).startsWith("S")).map(currentOf)
        const order = [currentOf("A"), currentOf("B"), currentOf("C")].concat(extra, ["timeline", currentOf("D")])
                      .filter(p => p !== "" && panelShown(p, true))
        if (order.length === 0)
            return
        const at = order.indexOf(activePanel)
        activatePanel(order[((at < 0 ? 0 : at + step) % order.length + order.length) % order.length])
    }

    // ---- The active panel --------------------------------------------------------
    // One way in for every path that makes a panel the one the keyboard
    // talks to (a tab or canvas click, Shift+number, cycling, closing, a
    // workspace or maximize change): the blue outline, Qt's keyboard focus
    // and the monitor J/K/L drive move together.
    property var timelineViews: []   // the TimelinePanels made (docked, maximized)
    // The slot a split frame hangs off, up to a top-level one.
    function rootSlot(slot) {
        const splits = layout.splits || {}
        for (let guard = 0; guard < 32; ++guard) {
            const parent = Object.keys(splits).find(k => splits[k] && splits[k].slot === slot)
            if (parent === undefined)
                return slot
            slot = parent
        }
        return slot
    }
    // On screen now: in front of its frame, the frame not hidden by the
    // workspace (Color has no timeline or bottom-left frame) nor behind a
    // maximized panel (unless ignoreMax).
    function panelShown(id, ignoreMax) {
        const color = workspaceMode === "color"
        if (id === "timeline")
            return !color && (ignoreMax || maximizedPanel === "" || maximizedPanel === "timeline")
        const slot = frameOf(id)
        if (slot === "" || currentOf(slot) !== id)
            return false
        if (isFloating(slot))
            return true
        if (color && rootSlot(slot) === "D")
            return false
        if (ignoreMax || maximizedPanel === "")
            return true
        return maximizedPanel !== "timeline" && !isFloating(frameOf(maximizedPanel)) && frameOf(maximizedPanel) === slot
    }
    // The Item that takes the keyboard for a panel.
    function focusTarget(id) {
        if (id === "timeline")
            return timelineViews.find(v => v.visible) || null
        return panelItems[id] || null
    }
    // The panel an item belongs to, or "".
    function panelOfItem(item) {
        const ids = Object.keys(panelItems)
        for (let it = item; it; it = it.parent) {
            if (timelineViews.includes(it))
                return "timeline"
            for (const id of ids)
                if (panelItems[id] === it)
                    return id
        }
        return ""
    }
    // Makes `id` the active panel: shown in front of its frame (a
    // maximized other panel restores; the timeline in Color goes back to
    // Edit), outlined, the keyboard's, and a monitor or the timeline the
    // one transport keys drive. `focus`: "take" (the default: a click, a
    // key) moves the keyboard there; "soft" only when no field or other
    // panel on screen has it; "keep" (or false) leaves it (keyboard
    // navigation between tabs keeps the tab).
    function activatePanel(id, focus) {
        if (!id)
            return
        if (id === "timeline" && workspaceMode === "color" && mainWindow && mainWindow.setMode)
            mainWindow.setMode("edit")
        if (id !== "timeline") {
            const slot = frameOf(id)
            if (slot === "")
                return
            setCurrent(slot, id)
        }
        if (maximizedPanel !== "" && !panelShown(id))
            maximizedPanel = ""
        focusHeld = true
        activePanel = id
        focusHeld = false
        monitorFor(id)
        if (focus !== false && focus !== "keep")
            focusPanel(id, focus !== "soft")
    }
    property bool focusHeld: false
    function monitorFor(id) {
        if (id === "source" || id === "program")
            activeMonitor = id
        else if (id === "timeline")
            activeMonitor = "program"
    }
    // Moves Qt's keyboard focus into the panel unless it is already there
    // or in a popup. Unforced, a text field or another panel on screen
    // keeps it. A panel just brought to the front joins its frame a
    // moment later, so one not on screen yet is tried again then.
    function focusPanel(id, force, retried) {
        const win = mainWindow
        const target = focusTarget(id)
        if (!win || !target)
            return
        // A menu item (Close Panel) runs with its menu still open: once it
        // has closed and handed focus back.
        if (openMenus > 0) {
            focusPending = { id: id, force: force }
            return
        }
        if (!target.visible) {
            if (!retried)
                Qt.callLater(() => { if (activePanel === id) focusPanel(id, force, true) })
            return
        }
        const focused = win.activeFocusItem
        for (let it = focused; it; it = it.parent)
            if (it === target || String(it).startsWith("QQuickOverlay"))
                return
        if (!force && focused && focused.visible && (focused.cursorVisible !== undefined || panelOfItem(focused) !== ""))
            return
        target.forceActiveFocus()
    }
    property var focusPending: null
    onOpenMenusChanged: {
        if (openMenus > 0 || !focusPending)
            return
        const p = focusPending
        focusPending = null
        Qt.callLater(() => { if (activePanel === p.id) focusPanel(p.id, p.force) })
    }
    // Clicks, Tab and code that focus something inside a panel make it the
    // active one, so the outline follows the keyboard (Project's search).
    function focusMoved() {
        const item = mainWindow ? mainWindow.activeFocusItem : null
        const id = item ? panelOfItem(item) : ""
        if (id !== "" && id !== activePanel) {
            focusHeld = true
            activePanel = id
            focusHeld = false
            monitorFor(id)
        }
    }
    readonly property Connections focusWatch: Connections {
        target: ui.mainWindow
        function onActiveFocusItemChanged() { ui.focusMoved() }
    }
    // Code that sets activePanel directly (a clip click, an edit) moves the
    // keyboard there too when nothing else on screen has it (it sat on a
    // hidden panel or the window).
    onActivePanelChanged: {
        monitorFor(activePanel)
        if (!focusHeld)
            focusPanel(activePanel, false)
    }
    // After the layout changes (a tab closed, a workspace applied, a
    // panel maximized or restored), an active panel no longer on screen
    // gives way to one that is.
    function reconcileActive() {
        if (panelShown(activePanel))
            return
        const held = frameOf(activePanel)
        const options = [maximizedPanel, held !== "" ? currentOf(held) : "", "timeline", "program",
                         currentOf("B"), currentOf("A"), currentOf("C"), currentOf("D")]
        const next = options.find(p => p && panelShown(p))
        if (!next)
            return
        // The keyboard leaves a panel gone from view, not a field being typed in.
        activatePanel(next, "soft")
    }
    onLayoutChanged: Qt.callLater(reconcileActive)
    onMaximizedPanelChanged: Qt.callLater(reconcileActive)
    function movePanel(id, slot, index) {
        const from = frameOf(id)
        const next = copyLayout()
        if (from !== "")
            next.frames[from] = next.frames[from].filter(p => p !== id)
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
        if (from === "")
            return
        const next = copyLayout()
        next.frames[from] = next.frames[from].filter(p => p !== id)
        commit(next)
        if (maximizedPanel === id)
            maximizedPanel = ""
        // The tab now in front of that frame takes over (else
        // reconcileActive picks one when the layout settles).
        const front = currentOf(from)
        if (activePanel === id && front !== "" && panelShown(front))
            activatePanel(front)
    }
    // Layouts saved while showPanel("timeline") could add a timeline tab
    // to a frame lose it: that tab never had anything to show.
    function withoutTimelineTab(saved) {
        if (!Object.keys(saved.frames).some(k => (saved.frames[k] || []).includes("timeline")))
            return saved
        const next = JSON.parse(JSON.stringify(saved))
        for (const k of Object.keys(next.frames))
            next.frames[k] = (next.frames[k] || []).filter(p => p !== "timeline")
        return next
    }
    function applyWorkspace(id) {
        workspace = id
        let saved = {}
        try { saved = JSON.parse(typeof prefs !== "undefined" ? prefs.workspaceLayouts : "{}") } catch (e) {}
        layout = saved[id] && saved[id].frames ? withoutTimelineTab(saved[id]) : savedLayoutOf(id)
        maximizedPanel = ""
        if (typeof prefs !== "undefined")
            prefs.set("workspaceName", id)
        layoutApplied()
    }
    // Reset to Saved Layout: the layout last saved with Save Changes to
    // this Workspace, else the workspace as it came. Moving panels about
    // changes only the working layout (kept per workspace).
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
    // Save Changes to this Workspace: the layout on screen (and its frame
    // sizes) becomes what Reset goes back to. A custom workspace's own
    // definition changes; a built-in one keeps its original for Edit
    // Workspaces' sake, with the saved layout on top.
    function saveWorkspaceChanges(sizes) {
        const entry = copyLayout()
        if (sizes)
            entry.sizes = sizes
        const i = customWorkspaces.findIndex(w => w.id === workspace)
        if (i >= 0) {
            const list = customWorkspaces.slice()
            entry.id = list[i].id
            entry.name = list[i].name
            if (list[i].mode)
                entry.mode = list[i].mode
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
        // A workspace saved in Color mode is one of Color's.
        if (workspaceMode === "color")
            entry.mode = "color"
        else
            delete entry.mode
        if (sizes)
            entry.sizes = sizes
        customWorkspaces = customWorkspaces.concat([entry])
        prefs.set("workspaceCustom", JSON.stringify(customWorkspaces))
        applyWorkspace(id)
    }
    // Export Workspace: the current layout (and its panel sizes) as a file
    // another machine can import; Import adds it as a custom workspace.
    function workspaceFile(sizes) {
        const w = projectWorkspace()
        const layout = JSON.parse(JSON.stringify(w.layout))
        if (sizes)
            layout.sizes = sizes
        return { format: "a1edit-workspace", version: 1, name: w.name, layout: layout }
    }
    function importWorkspaceFile(data) {
        if (!data || data.format !== "a1edit-workspace" || !data.layout || !data.layout.frames)
            return false
        const entry = JSON.parse(JSON.stringify(data.layout))
        entry.id = "custom-" + Date.now()
        let name = String(data.name || "Imported")
        while (builtInWorkspaces.concat(customWorkspaces).some(w => w.name === name))
            name += " " + qsTr("(Imported)")
        entry.name = name
        customWorkspaces = customWorkspaces.concat([entry])
        prefs.set("workspaceCustom", JSON.stringify(customWorkspaces))
        applyWorkspace(entry.id)
        return true
    }
    function deleteWorkspace(id) {
        customWorkspaces = customWorkspaces.filter(w => w.id !== id)
        prefs.set("workspaceCustom", JSON.stringify(customWorkspaces))
        if (workspace === id)
            applyWorkspace("editing")
    }
    function restoreWorkspaces() {
        try { customWorkspaces = JSON.parse(prefs.workspaceCustom || "[]") } catch (e) { customWorkspaces = [] }
        try { workspaceOrder = JSON.parse(prefs.workspaceOrder || "[]") } catch (e) { workspaceOrder = [] }
        try { hiddenWorkspaces = JSON.parse(prefs.workspaceHidden || "[]") } catch (e) { hiddenWorkspaces = [] }
        applyWorkspace(prefs.workspaceName || "editing")
    }

    // Events panel: what the app has told me, newest first.
    property var events: []
    property int eventSerial: 0
    function logEvent(text) {
        // Each with its own number, so the Events list can keep its rows.
        events = [{ id: ++eventSerial, time: new Date().toLocaleTimeString(Qt.locale(), "HH:mm:ss"), text: text }].concat(events).slice(0, 500)
    }

    signal toast(string text)
    signal sourceTabRequested()
    // The iXML track names an audio clip plays: the one it picks, a pair,
    // or all of them for the whole file ("" when the file names none).
    // `channels` from the clip's model (its channel mode), so a binding on
    // this follows a Channels change; read from the clip when not given.
    function ixmlChannels(clipId, path, channels) {
        const names = mediaMeta.channelNames(path)
        if (!names || names.length === 0)
            return ""
        const c = channels !== undefined ? channels : (timeline.clip(clipId).channels || 0)
        if (c >= 64)
            return [names[2 * (c - 64)], names[2 * (c - 64) + 1]].filter(n => !!n).join(" + ")
        if (c >= 16)
            return names[c - 16] || ""
        if (c === 1 || c === 2)
            return names[c - 1] || ""
        return names.join(", ")
    }
    signal effectControlsRequested()
    // Double-clicking a counting leader re-opens its setup (Main's New Item dialog).
    signal leaderEditRequested(int id)
    signal markerEditRequested(real frame)
    // A clip marker's Marker dialog: the clip and the marker's source frame.
    signal clipMarkerEditRequested(int clipId, real frame)
    signal newBinRequested()
    // Edit > Find (Ctrl+F) and Select Find Box (Shift+F): the Project
    // panel's search field takes the keyboard.
    signal findRequested()
    signal lookImported(string path)
    signal transitionGradientPicked(string path)
    signal projectViewRequested(bool list)
    // "list", "icon" or "freeform"; and Freeform's "align" or "reset" to grid.
    signal projectViewModeRequested(string mode)
    signal freeformArrangeRequested(string how)
    // Button Editor for a monitor ("source" or "program").
    signal buttonEditorRequested(string monitor)
    // View > Add Guide… on the Program Monitor.
    signal addGuideRequested()
    // The effect last picked in Effect Controls ({clipId, index}, or null):
    // a Transform effect picked gets the Program Monitor's box.
    property var pickedEffect: null
    function editMarker(frame) { markerEditRequested(frame) }
    function markerNames() {
        return [qsTr("Green"), qsTr("Red"), qsTr("Purple"), qsTr("Orange"), qsTr("Yellow"), qsTr("White"), qsTr("Blue"), qsTr("Cyan")]
    }

    function player() { return activeMonitor === "source" ? source : program }
    // Keys that only look and listen (play, step, shuttle, In and Out):
    // from the keyboard they go to what is under the pointer, as in
    // Premiere: a hover scrubbed Project clip, the Source or Program
    // Monitor, or the timeline (Program). Edits stay with the active panel.
    function hoverTransport(id) {
        return id.startsWith("play.") || id === "markers.in" || id === "markers.out" || id === "markers.goIn" || id === "markers.goOut"
    }
    // A key command is running: panels it shows take the keyboard.
    property bool commandRunning: false
    function runKey(id, run) {
        const was = commandRunning
        commandRunning = true
        try { runHovered(id, run) } finally { commandRunning = was }
    }
    function runHovered(id, run) {
        const over = hoveredPanel
        if (over === "" || over === activePanel || !hoverTransport(id) || !panelShown(over)) {
            run()
            return
        }
        const item = panelItems[over]
        if (item && item.hoverKey && item.hoverKey(id))
            return
        const monitor = over === "timeline" ? "program" : over === "source" || over === "program" ? over : ""
        if (monitor === "" || monitor === activeMonitor) {
            run()
            return
        }
        const was = activeMonitor
        activeMonitor = monitor
        try { run() } finally { if (activeMonitor === monitor) activeMonitor = was }
    }
    function run(id) {
        if (!registry)
            return
        const was = commandRunning
        commandRunning = true
        try { registry.run(id) } finally { commandRunning = was }
    }
    function commandLabel(id) { return registry ? registry.label(id) : id }
    // A focused control's own keys: Space, Return and Enter press it, and
    // with arrows (tab strips) Left and Right move along. Taken at
    // ShortcutOverride so the app's shortcuts on those keys wait.
    function isActivationKey(event, arrows) {
        // Plain keys only (Enter on the keypad too): Shift+Space and the
        // like stay the app's.
        if (event.modifiers & ~Qt.KeypadModifier)
            return false
        const k = event.key
        return k === Qt.Key_Space || k === Qt.Key_Return || k === Qt.Key_Enter
            || (arrows && (k === Qt.Key_Left || k === Qt.Key_Right))
    }
    function commandEnabled(id) { return registry ? registry.enabled(id) : true }
    // A toggle command's state for its menu tick, or undefined for a plain one.
    function commandChecked(id) { const c = registry ? registry.byId[id] : null; return c && c.checked ? c.checked() : undefined }
    function showSourceTab() { sourceTabRequested() }

    function placeDragProxy(item, x, y) {
        if (!dragProxy || dragProxy.Drag.active)
            return
        const p = item.mapToItem(dragProxy.parent, x, y)
        dragProxy.x = p.x - dragProxy.width / 2
        dragProxy.y = p.y - dragProxy.height / 2
    }
    // While a drag is on, the proxy's centre is the pointer: MouseArea's
    // own drag only starts moving it past the threshold, which left the
    // label and the timeline's ghost clip trailing the pointer.
    function followPointer(item, x, y) {
        if (!dragProxy || !dragProxy.Drag.active)
            return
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
        if (dragProxy && dragProxy.Drag.active)
            dragProxy.Drag.drop()
        if (dragProxy)
            dragProxy.Drag.active = false
        dragMedia = null
        dropPreview = false
    }
    function cancelMediaDrag() {
        if (dragProxy)
            dragProxy.Drag.active = false
        dragMedia = null
        dropPreview = false
    }
}
