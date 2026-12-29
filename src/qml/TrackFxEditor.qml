import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import QtQuick.Window

// Premiere's Track Fx Editor: one effect in one insert slot, in its own
// window. DeNoise and the Multiband Compressor get their full panels over a
// live spectrum of the track; every other effect gets its controls in rows.
// The EQs and loudness meters have their own panels (EqEditorPanel,
// LoudnessPanel). It also opens on a clip's effect (Custom Setup in Effect
// Controls), where edits go through the clip's keyframes.
Window {
    id: editor
    // Escape or Cmd+W closes it, as the app's dialogs.
    Shortcut { sequences: [StandardKey.Cancel, StandardKey.Close]; context: Qt.WindowShortcut; onActivated: editor.close() }
    property int track: -1
    property int slot: 0
    property int clipId: 0        // a clip's effect instead of a track's
    property int effectIndex: -1
    property var fx: null
    property var loudness: ({})
    readonly property string meterKey: clipId ? "c" + clipId + ":" + effectIndex : "t" + track + ":" + slot
    readonly property bool eqType: ["parametricEq", "graphicEq10", "graphicEq20", "graphicEq30", "fftFilter"].includes(type)
    readonly property bool meterType: type === "loudnessRadar" || type === "loudnessMeter"
    readonly property bool dynamicsType: ["compressor", "singleBand", "tubeCompressor", "expander", "limiter", "noiseGate", "dynamics", "loudnessMaximizer"].includes(type)
    // The last ten seconds of gain reduction and input level (dB, one a tick),
    // for the dynamics graphs and the gate's noise floor.
    property var reductionHistory: []
    property var inputHistory: []
    property int historyRevision: 0 // bumped as the histories grow in place
    // The effect's values by key, for the curve functions.
    // The repeats a delay makes, for its tap display: [{t (s), db, side}]
    // where side is -1 left, 1 right, 0 both; down to -60 dB.
    function delayTaps() {
        const v = (k) => value(k)
        const out = []
        const repeat = (t, firstDb, gain, side, alternate) => {
            let db = firstDb
            for (let k = 1; k <= 32 && db > -60 && t > 0; ++k) {
                out.push({ t: t * k, db: db, side: alternate ? (k % 2 ? -1 : 1) : side })
                if (gain <= 0)
                    break
                db += 20 * Math.log10(Math.min(gain, 0.999))
            }
        }
        if (type === "delay")
            repeat(v("time") / 1000, 0, v("feedback") / 100, 0, v("pingPong") >= 0.5)
        else if (type === "stereoDelay") {
            repeat(v("leftTime") / 1000, 0, v("feedback") / 100, -1, false)
            repeat(v("rightTime") / 1000, 0, v("feedback") / 100, 1, false)
        } else if (type === "analogDelay")
            repeat(v("delay") / 1000, 20 * Math.log10(Math.max(0.001, v("wet") / 100)), v("feedback") / 100, 0, false)
        else if (type === "audioEcho")
            repeat(v("delay"), 20 * Math.log10(Math.max(0.001, v("decay"))), v("decay"), 0, false)
        else if (type === "multitapDelay")
            for (let i = 1; i <= 4; ++i) {
                const pan = v("pan" + i)
                repeat(v("delay" + i), v("level" + i), v("feedback" + i) / 100, pan < -33 ? -1 : pan > 33 ? 1 : 0, false)
            }
        return out
    }
    function valueMap() {
        const m = {}
        if (fx) {
            for (const p of fx.params)
                m[p.key] = p.value
            for (const s of fx.strings || [])
                if (s.value !== undefined)
                    m[s.key] = s.value
        }
        return m
    }
    // User presets, every effect's own list in prefs (audioUserPresets:
    // {type: [{name, values}]}), offered after the built-in ones.
    function userPresets(kind) {
        const all = prefs.audioUserPresets || {}
        return (all[kind] || []).map(p => ({ name: p.name, values: p.values, user: true }))
    }
    function saveUserPreset(name) {
        name = name.trim()
        if (!fx || name === "")
            return
        const all = Object.assign({}, prefs.audioUserPresets || {})
        const list = (all[type] || []).filter(p => p.name !== name)
        list.push({ name: name, values: valueMap() })
        list.sort((a, b) => a.name.localeCompare(b.name))
        all[type] = list
        prefs.set("audioUserPresets", all)
    }
    function deleteUserPreset(name) {
        const all = Object.assign({}, prefs.audioUserPresets || {})
        all[type] = (all[type] || []).filter(p => p.name !== name)
        if (all[type].length === 0)
            delete all[type]
        prefs.set("audioUserPresets", all)
    }
    // Noise floor: the quietest tenth of the input heard so far (dB), or
    // NaN with under two seconds heard.
    function noiseFloor() {
        const heard = inputHistory.filter(v => v > -89)
        if (heard.length < 30)
            return NaN
        const sorted = heard.slice().sort((a, b) => a - b)
        return sorted[Math.floor(sorted.length * 0.1)]
    }
    // Noise Gate: the threshold 6 dB over the noise floor.
    function setGateFromNoise() {
        const floor = noiseFloor()
        if (isNaN(floor))
            return false
        const def = param("threshold")
        set("threshold", Math.round(Math.max(def ? def.min : -96, Math.min(def ? def.max : 0, floor + 6)) * 2) / 2)
        return true
    }
    property string clipName
    readonly property string type: fx ? fx.type : ""
    readonly property string trackName: { const t = timeline.tracks.find(t => t.index === track); return t ? t.name : "" }
    property var spectrum: []
    property var inputLevels: [-90, -90]
    // Stereo image effects show the phase correlation going in and out.
    readonly property bool stereoType: ["stereo", "haas", "midSide", "stereoRotation", "monoSum", "polarity", "phaseAlign",
                                        "autoPan", "vocalReduction", "doppler", "audioInvert", "swapChannels"].includes(type) || modulationType
    // Effects that widen with modulated or offset copies: the editor checks
    // that their output still holds up summed to mono.
    readonly property bool modulationType: ["chorus", "ensemble", "flanger", "rotary", "vibrato", "stereoDelay", "phaser"].includes(type)
    property real monoLoss: 0
    property var scopePoints: []
    // Spectral repair effects: how much each band is turned down right now,
    // measured as output over input and smoothed, with the input under it.
    readonly property bool spectralType: ["noiseReduction", "denoise", "adaptiveNoise", "dehiss", "windReduction", "dereverb", "dehummer",
                                          "decrackle", "debreath", "deplosive", "vocalReduction", "fftFilter", "filterCurve"].includes(type)
    property var maskDb: []
    property var inputSpectrum: []
    property var correlation: [0, 0]
    property var outputLevels: [-90, -90]
    property var reduction: [0, 0, 0, 0]

    title: !fx ? qsTr("Track Fx Editor")
             : clipId ? qsTr("Clip Fx Editor - %1: %2, %3, Effect %4").arg(fx.name).arg(trackName).arg(clipName).arg(effectIndex + 1)
             : qsTr("Track Fx Editor - %1: %2, Slot %3").arg(fx.name).arg(trackName).arg(slot + 1)
    flags: Qt.Tool
    color: Style.panel
    readonly property int defaultWidth: type === "dynamics" ? 640 : type === "multiband" ? 620 : type === "denoise" ? 640
         : type === "parametricEq" ? 980 : type === "compressor" ? 640 : type === "limiter" ? 540 : type === "deesser" ? 580
         : type === "graphicEq30" ? 980 : type === "graphicEq20" ? 760 : eqType ? 600 : meterType ? 520 : 480
    readonly property int defaultHeight: type === "dynamics" ? 560 : type === "multiband" ? 620 : type === "denoise" ? 400
         : type === "parametricEq" ? 640 : type === "compressor" ? 760 : type === "limiter" ? 340 : type === "deesser" ? 520
         : eqType ? 480 : type === "loudnessRadar" ? 600 : meterType ? 520 : Math.min(560, 140 + (fx ? fx.params.length : 0) * 30)
    width: defaultWidth
    height: defaultHeight
    minimumWidth: 360
    minimumHeight: 200
    // Each effect's editor opens at the size it was last left at
    // (prefs fxEditorSizes: {type: [width, height]}), else its own default.
    property bool sizing: false
    function applySize() {
        sizing = true
        const saved = (prefs.fxEditorSizes || {})[type]
        width = saved ? saved[0] : defaultWidth
        height = saved ? saved[1] : defaultHeight
        sizing = false
    }
    function resetSize() {
        const all = Object.assign({}, prefs.fxEditorSizes || {})
        delete all[type]
        prefs.set("fxEditorSizes", all)
        applySize()
    }
    Timer {
        id: sizeSave
        interval: 400
        onTriggered: {
            if (!editor.type || (editor.width === editor.defaultWidth && editor.height === editor.defaultHeight))
                return
            const all = Object.assign({}, prefs.fxEditorSizes || {})
            all[editor.type] = [editor.width, editor.height]
            prefs.set("fxEditorSizes", all)
        }
    }
    onWidthChanged: if (visible && !sizing) sizeSave.restart()
    onHeightChanged: if (visible && !sizing) sizeSave.restart()

    // A/B compare: two sets of settings to flip between; switching stores
    // what's on now in its slot and brings back the other (a first switch
    // starts B as a copy of A).
    property string abSlot: "a"
    property var abStore: ({})
    function switchAb(to) {
        if (to === abSlot || !fx)
            return
        const store = Object.assign({}, abStore)
        store[abSlot] = valueMap()
        if (store[to])
            applyPreset(store[to])
        abStore = store
        abSlot = to
    }
    function copyAb() {
        const store = Object.assign({}, abStore)
        store[abSlot === "a" ? "b" : "a"] = valueMap()
        abStore = store
    }
    function resetAb() {
        abStore = {}
        abSlot = "a"
    }
    // Listen (an EQ band solo) is for while the editor is open.
    onVisibleChanged: {
        analysed = false // a fresh reading when it shows again
        if (!visible && fx && param("listen") && value("listen") !== 0)
            set("listen", 0)
    }

    function show(trackIndex, slotIndex) {
        resetAb()
        clipId = 0
        effectIndex = -1
        reductionHistory = []
        inputHistory = []
        track = trackIndex
        slot = slotIndex
        refresh()
        applySize()
        audioTap.track = trackIndex
        visible = true
        raise()
        requestActivate()
    }
    function showClip(id, index) {
        if (id !== clipId || index !== effectIndex)
            resetAb()
        reductionHistory = []
        inputHistory = []
        const c = timeline.clip(id)
        if (!c.clipId)
            return
        clipId = id
        effectIndex = index
        track = c.track
        slot = index
        refresh()
        applySize()
        audioTap.track = c.track
        visible = true
        raise()
        requestActivate()
    }
    function refresh() {
        if (clipId) {
            const c = timeline.clip(clipId, program.position)
            const list = c.effects || []
            fx = list.find(e => e.index === effectIndex) || null
            clipName = c.name || ""
        } else {
            const list = timeline.trackEffects(track, program.position)
            fx = list[slot] || null
        }
        if (!fx && visible)
            close()
    }
    // The rows' model: only a different effect or row count rebuilds them.
    readonly property int paramCount: fx ? fx.params.length : 0
    readonly property var emptyParam: ({ key: "", label: "", value: 0, min: 0, max: 1, step: 1, decimals: 0, suffix: "",
                                         choices: [], animatable: false })
    // Whether a value can change with the playhead (keyframes on a clip's
    // effect, automation on a track's): only then does playback refresh it.
    readonly property bool followsPlayhead: !!fx && fx.params.some(p => p.animated === true || p.automated === true)
    function value(key) {
        const p = fx ? fx.params.find(p => p.key === key) : null
        return p ? p.value : 0
    }
    function param(key) { return fx ? fx.params.find(p => p.key === key) : null }
    // An effect's text (Dynamics Processing's curve, the Channel Map).
    // With `label` it is an undo step of its own; without, quick edits in
    // a row (a drag) merge into one.
    function setText(key, v, label) {
        if (label) {
            const values = {}
            values[key] = v
            if (clipId)
                timeline.setParams(clipId, effectIndex, values, program.position, label)
            else
                timeline.setTrackEffectParams(track, slot, values, label)
        } else if (clipId) {
            timeline.setString(clipId, effectIndex, key, v)
        } else {
            timeline.setTrackEffectString(track, slot, key, v)
        }
    }
    // The footer, as Premiere's: how many channels go in and come out, by
    // the clip's or track's layout and the Channel Map ("In: 1 | Out: 1"
    // for a mono clip, 6 for 5.1 in a 5.1 mix).
    readonly property string ioText: {
        const io = fx ? (timeline.historyIndex, fx, timeline.effectChannels(clipId, track, clipId ? effectIndex : slot)) : ({})
        return io.in !== undefined ? qsTr("In: %1 | Out: %2").arg(io.in).arg(io.out) : ""
    }
    // Sets a multiband band's value (key without the band number, band 1-4);
    // with Link Band Controls on, every band moves by the same amount.
    function setBand(key, band, v) {
        const bands = value("link") >= 0.5 ? [1, 2, 3, 4] : [band]
        const delta = v - value(key + band)
        for (const b of bands) {
            const def = param(key + b)
            const moved = value(key + b) + delta
            set(key + b, def ? Math.max(def.min, Math.min(def.max, moved)) : moved)
        }
    }
    // The track (or submix) the slot is on, for its automation mode and
    // Safe During Write.
    readonly property var busInfo: track >= 1000 ? (timeline.submixes.find(s => s.index === track) || {})
                                                 : (timeline.tracks.find(t => t.index === track) || {})
    function safeId(key) { return "fx:" + slot + ":" + key }
    function isSafe(key) { return !clipId && (busInfo.safe || []).includes(safeId(key)) }
    function set(key, v) {
        if (clipId) {
            timeline.setParam(clipId, effectIndex, key, v, program.position)
            return
        }
        // As the mixer's faders: Write, Latch and Touch record the move
        // while playing; an automated parameter takes a point; a safe one
        // isn't written over.
        const p = param(key)
        const mode = busInfo.automation || "read"
        const writing = program.playing && ["write", "latch", "touch"].includes(mode)
        const automated = p && p.automated === true
        if (writing && isSafe(key) && automated)
            return
        if (p && p.animatable && ((writing && !isSafe(key)) || (automated && mode !== "off")))
            timeline.writeTrackEffectAutomation(track, slot, key, v, program.position)
        else
            timeline.setTrackEffectParam(track, slot, key, v)
    }
    PMenu {
        id: safeMenu
        objectName: "fxSafeMenu"
        property string key
        PMenuItem {
            objectName: "fxSafeDuringWrite"
            text: qsTr("Safe During Write")
            checkable: true
            checked: editor.isSafe(safeMenu.key)
            onTriggered: timeline.setTrackSafe(editor.track, editor.safeId(safeMenu.key), !editor.isSafe(safeMenu.key))
        }
    }
    function safeMenuItem() { return safeMenu.itemAt(0) }
    function openSafeMenu(key) {
        if (clipId)
            return
        safeMenu.key = key
        safeMenu.popup()
    }
    function toggleEnabled() {
        if (clipId)
            timeline.setEffectEnabled(clipId, effectIndex, !fx.enabled)
        else
            timeline.setTrackEffectEnabled(track, slot, !fx.enabled)
    }
    onClosing: audioTap.track = -1
    Connections { target: timeline; function onChanged() { if (editor.visible) editor.refresh() } }
    // Keyframed and automated values follow the playhead.
    // Only when one is: refreshing every frame of playback rebuilt the
    // editor's bindings 30 times a second for values that don't move.
    Connections { target: program; function onPositionChanged() { if (editor.visible && editor.followsPlayhead) editor.refresh() } }
    // 30 times a second: what one tick reads is cheap (a 120-band Goertzel
    // spectrum of 2048 samples, peak levels; under a millisecond).
    // Only while the sound moves and the window can be seen: stopped or
    // minimised, each tick still built and handed over new arrays. One
    // reading is still taken after opening or switching effect, so a still
    // picture has its spectrum and meters.
    property bool analysed: false
    onTypeChanged: analysed = false
    Timer {
        interval: 33
        repeat: true
        running: editor.visible && editor.visibility !== Window.Minimized && (program.playing || !editor.analysed)
        onTriggered: {
            editor.analysed = true
            const input = editor.type === "multiband" && editor.value("spectrumInput") >= 0.5
            editor.spectrum = audioTap.spectrum(input, 120)
            editor.inputLevels = audioTap.levels(true)
            editor.outputLevels = audioTap.levels(false)
            if (editor.stereoType)
                editor.correlation = [audioTap.correlation(true), audioTap.correlation(false)]
            if (editor.modulationType)
                editor.monoLoss = audioTap.monoLoss(false)
            if (editor.stereoType)
                editor.scopePoints = audioTap.goniometer(false, 1024)
            if (editor.spectralType) {
                const before = audioTap.spectrum(true, 120), after = input ? audioTap.spectrum(false, 120) : editor.spectrum
                const old = editor.maskDb, mask = []
                for (let b = 0; b < before.length; ++b) {
                    // Only where there is something to measure; bands of
                    // silence keep their last reading.
                    const now = before[b] > -80 ? Math.max(-48, Math.min(6, after[b] - before[b])) : (old.length > b ? old[b] : 0)
                    mask.push(old.length > b ? old[b] * 0.8 + now * 0.2 : now)
                }
                editor.maskDb = mask
                editor.inputSpectrum = before
            }
            editor.reduction = audioTap.reduction()
            if (editor.dynamicsType) {
                // In place, then one revision bump for the history canvas
                // (two fresh 150-value arrays 30 times a second before).
                const keep = 150
                const r = editor.reductionHistory, inp = editor.inputHistory
                r.push(editor.reduction[0] || 0)
                inp.push(Math.max(editor.inputLevels[0], editor.inputLevels[1]))
                if (r.length > keep) r.shift()
                if (inp.length > keep) inp.shift()
                ++editor.historyRevision
            }
            if (editor.meterType) {
                // Nothing measured yet (or not playing): keep the last reading.
                const reading = audioTap.loudness(editor.meterKey)
                if (reading.seconds !== undefined)
                    editor.loudness = reading
            }
        }
    }

    // ---- Presets: served from audiopresets.cpp + user presets in prefs -----------------
    function presetList(kind) {
        return audioTap.presets(kind).concat(userPresets(kind))
    }
    // Which of `list` ({name, values}; null values is (Default)) the
    // effect's values now equal, -1 for none. A preset names only the
    // values it sets; the first that fits wins.
    function matchingPreset(list) {
        if (!fx)
            return -1
        const same = (a, b) => typeof a === "number" || typeof b === "number" ? Math.abs(Number(a) - Number(b)) < 1e-6 : String(a) === String(b)
        const skip = { bypass: true, channelMap: true }
        for (let i = 0; i < list.length; ++i) {
            const values = list[i].values
            let fits = true
            if (values === null) {
                for (const p of fx.params)
                    if (!skip[p.key] && !same(p.value, p.defaultValue)) { fits = false; break }
            } else {
                for (const key of Object.keys(values)) {
                    if (skip[key])
                        continue
                    const p = fx.params.find(q => q.key === key)
                    const t = p ? null : (fx.strings || []).find(q => q.key === key)
                    if (p ? !same(p.value, values[key]) : t ? !same(t.value, values[key]) : false) { fits = false; break }
                }
            }
            if (fits)
                return i
        }
        return -1
    }
    // Every value at once, as one undo step: (Default) puts them all back.
    function applyPreset(values) {
        const all = {}
        for (const p of fx.params)
            all[p.key] = values === null ? p.defaultValue : (values[p.key] !== undefined ? values[p.key] : p.value)
        for (const s of fx.strings || [])
            if (values === null || values[s.key] !== undefined)
                all[s.key] = values === null ? s.defaultValue : values[s.key]
        if (clipId)
            timeline.setParams(clipId, effectIndex, all, program.position, qsTr("Apply Preset"))
        else
            timeline.setTrackEffectParams(track, slot, all, qsTr("Apply Preset"))
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 8
            spacing: 8
            IconButton {
                icon: "power"
                checked: editor.fx ? editor.fx.enabled : false
                tip: qsTr("Turn the effect on or off")
                onClicked: editor.toggleEnabled()
            }
            // A clip's editor switches between the clip's effects.
            PComboBox {
                objectName: "clipFxBox"
                visible: editor.clipId > 0
                Layout.preferredWidth: 160
                boxed: true
                // historyIndex: added, removed or reordered effects show.
                readonly property var list: editor.clipId ? (timeline.historyIndex, timeline.clip(editor.clipId).effects || []) : []
                model: list.map(e => e.name)
                currentIndex: list.findIndex(e => e.index === editor.effectIndex)
                onActivated: (i) => editor.showClip(editor.clipId, list[i].index)
            }
            Row {
                spacing: 2
                Repeater {
                    model: ["a", "b"]
                    PButton {
                        required property string modelData
                        objectName: "ab" + modelData.toUpperCase()
                        compact: true
                        checkable: true
                        checked: editor.abSlot === modelData
                        text: modelData.toUpperCase()
                        implicitWidth: 26
                        onClicked: { editor.switchAb(modelData); checked = Qt.binding(() => editor.abSlot === modelData) }
                    }
                }
                PButton {
                    compact: true
                    text: editor.abSlot === "a" ? qsTr("A→B") : qsTr("B→A")
                    implicitWidth: 44
                    onClicked: editor.copyAb()
                }
            }
            Text { text: qsTr("Presets:"); color: Style.textDim; font.pixelSize: Style.body }
            PComboBox {
                id: fxPresetBox
                Layout.fillWidth: true
                boxed: true
                objectName: "fxPresetBox"
                readonly property var list: [{ name: qsTr("(Default)"), values: null }].concat(editor.presetList(editor.type))
                model: list.map(p => p.user ? "★ " + p.name : p.name)
                // The preset the values now match shows as picked, as in
                // Premiere; once a value is changed by hand, "(Custom)".
                readonly property int matching: editor.matchingPreset(list)
                readonly property var activePreset: matching >= 0 ? list[matching] : null
                currentIndex: matching
                displayText: matching >= 0 ? currentText : qsTr("(Custom)")
                onActivated: (index) => {
                    editor.applyPreset(list[index].values)
                    // A click sets currentIndex itself; follow the values again.
                    Qt.callLater(() => { currentIndex = Qt.binding(() => matching) })
                }
            }
            IconButton {
                objectName: "fxPresetSave"
                icon: "save"
                iconSize: 14
                tip: qsTr("Save current settings as a preset")
                onClicked: presetPrompt.ask(qsTr("Save Preset"), "", (text) => editor.saveUserPreset(text))
            }
            IconButton {
                objectName: "fxPresetDelete"
                icon: "trash"
                iconSize: 14
                enabled: !!(fxPresetBox.activePreset && fxPresetBox.activePreset.user)
                tip: qsTr("Delete selected user preset")
                onClicked: if (fxPresetBox.activePreset && fxPresetBox.activePreset.user) editor.deleteUserPreset(fxPresetBox.activePreset.name)
            }
            IconButton {
                objectName: "fxPresetMenu"
                icon: "more"
                iconSize: 14
                tip: qsTr("Manage user presets")
                onClicked: userPresetMenu.popup()
            }
            PMenu {
                id: userPresetMenu
                PMenuItem {
                    text: qsTr("Save Preset…")
                    onTriggered: presetPrompt.ask(qsTr("Save Preset"), "", (text) => editor.saveUserPreset(text))
                }
                PMenu {
                    title: qsTr("Delete Preset")
                    enabled: editor.userPresets(editor.type).length > 0
                    Repeater {
                        model: editor.userPresets(editor.type)
                        PMenuItem {
                            required property var modelData
                            text: modelData.name
                            onTriggered: editor.deleteUserPreset(modelData.name)
                        }
                    }
                }
            }
        }

        Loader {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 10
            Layout.rightMargin: 10
            sourceComponent: editor.type === "denoise" ? denoisePanel : editor.type === "multiband" ? multibandPanel
                           : editor.type === "limiter" ? limiterPanel : editor.type === "deesser" ? deesserPanel
                           : editor.type === "compressor" ? dpPanel
                           : editor.type === "dynamics" ? knobDynamicsPanel
                           : editor.eqType ? eqPanel : editor.meterType ? loudnessPanel
                           : editor.dynamicsType ? dynamicsPanel : genericPanel
        }
        Text {
            objectName: "fxInOut"
            Layout.margins: 8
            text: editor.ioText
            color: Style.textDim
            font.pixelSize: Style.small
        }
    }

    // ---- Spectrum ----------------------------------------------------------------------
    // A live spectrum on a log frequency axis (20 Hz to 20 kHz) and a dB axis
    // (0 to -80), filled per band when `colors` are given.
    component Spectrum: Item {
        id: graph
        property var levels: editor.spectrum
        property var crossovers: []   // Hz
        property var colors: []       // one per band (crossovers.length + 1)
        property color fill: Style.meterLow
        property var thresholds: []   // dB per band, drawn as draggable lines when given
        signal crossoverMoved(int index, real hz)
        signal thresholdMoved(int index, real db)
        function xOf(hz) { return width * Math.log(hz / 20) / Math.log(1000) }
        function hzAt(x) { return 20 * Math.pow(1000, Math.max(0, Math.min(1, x / width))) }
        function yOf(dbValue) { return height * Math.max(0, Math.min(1, -dbValue / 80)) }
        onLevelsChanged: canvas.requestPaint()
        onWidthChanged: canvas.requestPaint()
        Rectangle { anchors.fill: parent; color: Style.gray(0.078); border.color: Style.line }
        Canvas {
            id: canvas
            anchors.fill: parent
            renderStrategy: Canvas.Cooperative
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                ctx.strokeStyle = Style.line
                ctx.lineWidth = 1
                for (const hz of [30, 40, 60, 100, 200, 300, 500, 1000, 2000, 3000, 4000, 6000, 10000, 20000]) {
                    const x = Math.round(graph.xOf(hz)) + 0.5
                    ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, height); ctx.stroke()
                }
                for (let d = -10; d > -80; d -= 10) {
                    const y = Math.round(graph.yOf(d)) + 0.5
                    ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke()
                }
                const levels = graph.levels
                if (!levels || levels.length < 2)
                    return
                const bands = Math.max(1, graph.colors.length)
                for (let b = 0; b < bands; ++b) {
                    const lo = b === 0 ? 20 : graph.crossovers[b - 1], hi = b === bands - 1 ? 20000 : graph.crossovers[b]
                    ctx.fillStyle = graph.colors.length ? graph.colors[b] : graph.fill
                    ctx.globalAlpha = 0.75
                    ctx.beginPath()
                    ctx.moveTo(graph.xOf(lo), height)
                    for (let i = 0; i < levels.length; ++i) {
                        const hz = 20 * Math.pow(1000, (i + 0.5) / levels.length)
                        if (hz < lo || hz > hi)
                            continue
                        ctx.lineTo(graph.xOf(hz), graph.yOf(levels[i]))
                    }
                    ctx.lineTo(graph.xOf(hi), height)
                    ctx.closePath()
                    ctx.fill()
                }
                ctx.globalAlpha = 1
            }
        }
        Repeater {
            model: graph.crossovers.length
            Rectangle {
                required property int index
                x: graph.xOf(graph.crossovers[index]) - 1
                width: 2
                height: graph.height
                color: crossMouse.containsMouse || crossMouse.pressed ? "white" : Style.textDim
                MouseArea {
                    id: crossMouse
                    x: -4
                    width: 10
                    height: parent.height
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: Qt.SizeHorCursor
                    onPositionChanged: (e) => { if (pressed) graph.crossoverMoved(index, Math.round(graph.hzAt(mapToItem(graph, e.x, 0).x))) }
                }
            }
        }
        // A band's threshold: a line across the band, dragged up and down.
        Repeater {
            model: graph.thresholds.length
            Rectangle {
                required property int index
                readonly property real lo: index === 0 ? 20 : graph.crossovers[index - 1]
                readonly property real hi: index === graph.thresholds.length - 1 ? 20000 : graph.crossovers[index]
                x: graph.xOf(lo) + 2
                width: Math.max(4, graph.xOf(hi) - graph.xOf(lo) - 4)
                y: graph.yOf(graph.thresholds[index]) - 1
                height: 2
                color: threshMouse.containsMouse || threshMouse.pressed ? "white" : (graph.colors[index] || Style.text)
                MouseArea {
                    id: threshMouse
                    y: -4
                    width: parent.width
                    height: 10
                    hoverEnabled: true
                    preventStealing: true
                    cursorShape: Qt.SizeVerCursor
                    onPositionChanged: (e) => {
                        if (!pressed)
                            return
                        const y = mapToItem(graph, 0, e.y).y
                        graph.thresholdMoved(index, Math.round(-80 * Math.max(0, Math.min(1, y / graph.height)) * 10) / 10)
                    }
                }
                Text {
                    anchors { left: parent.left; bottom: parent.top; leftMargin: 2 }
                    visible: threshMouse.containsMouse || threshMouse.pressed
                    text: graph.thresholds[parent.index].toFixed(1) + " dB"
                    color: "white"
                    font.pixelSize: 9
                }
            }
        }
        // Axis labels: Hz under, dB on the right.
        Repeater {
            model: [["Hz", 20], ["30", 30], ["40", 40], ["60", 60], ["100", 100], ["200", 200], ["300", 300], ["500", 500], ["1k", 1000],
                    ["2k", 2000], ["3k", 3000], ["4k", 4000], ["6k", 6000], ["10k", 10000], ["20k", 20000]]
            Text {
                required property var modelData
                x: Math.max(0, graph.xOf(modelData[1]) - width / 2)
                y: graph.height + 2
                text: modelData[0]
                color: Style.textFaint
                font.pixelSize: 9
            }
        }
        Repeater {
            model: graph.height > 180 ? [0, -10, -20, -30, -40, -50, -60, -70, -80] : [0, -20, -40, -60, -80]
            Text {
                required property real modelData
                x: graph.width + 4
                y: graph.yOf(modelData) - 6
                text: modelData === 0 ? "dB" : modelData
                color: Style.textFaint
                font.pixelSize: 9
            }
        }
    }

    // A small vertical meter (dB, 0 to -60).
    component DbMeter: Rectangle {
        id: dbMeter
        property real level: -90
        width: 6
        color: Style.meterWell
        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: parent.height * Math.max(0, Math.min(1, 1 + dbMeter.level / 60))
            gradient: Gradient {
                GradientStop { position: 0.0; color: Style.meterWarm }
                GradientStop { position: 0.25; color: Style.meterOk }
                GradientStop { position: 1.0; color: Style.meterLow }
            }
        }
    }

    // A gain fader with a meter beside it, as the editors' Output Gain.
    component GainFader: ColumnLayout {
        id: gainFader
        property string key
        property real from: -18
        property real to: 18
        property var levels: [-90, -90]
        spacing: 4
        RowLayout {
            Layout.fillHeight: true
            spacing: 6
            Slider {
                id: gainSlider
                orientation: Qt.Vertical
                Layout.fillHeight: true
                from: gainFader.from
                to: gainFader.to
                value: editor.value(gainFader.key)
                onMoved: editor.set(gainFader.key, Math.round(value * 10) / 10)
                handle: Rectangle {
                    x: gainSlider.leftPadding + gainSlider.availableWidth / 2 - width / 2
                    y: gainSlider.topPadding + gainSlider.visualPosition * (gainSlider.availableHeight - height)
                    width: 12; height: 12; radius: 6
                    color: gainSlider.pressed ? "white" : Style.textDim
                    // Reset on the handle only: a press there doesn't move the
                    // value, so the reset is the one undo step (a double-click
                    // on the track jumped there first, a second step).
                    TapHandler { onDoubleTapped: editor.set(gainFader.key, 0) }
                }
                background: Rectangle {
                    x: gainSlider.leftPadding + gainSlider.availableWidth / 2 - 1
                    width: 2
                    height: gainSlider.availableHeight
                    y: gainSlider.topPadding
                    color: Style.fieldBorder
                }
            }
            DbMeter { Layout.fillHeight: true; level: gainFader.levels[0] }
            DbMeter { Layout.fillHeight: true; level: gainFader.levels[1] }
        }
        RowLayout {
            spacing: 4
            Text { text: qsTr("Gain:"); color: Style.textDim; font.pixelSize: Style.small }
            HotNumber {
                value: editor.value(gainFader.key)
                from: gainFader.from; to: gainFader.to; decimals: 1; step: 0.1; suffix: " dB"
                onEdited: (v) => editor.set(gainFader.key, v)
            }
        }
    }

    // ---- DeNoise -------------------------------------------------------------------------
    Component {
        id: denoisePanel
        RowLayout {
            spacing: 14
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 10
                Spectrum {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.rightMargin: 24
                    Layout.bottomMargin: 14
                }
                RowLayout {
                    spacing: 6
                    Text { text: qsTr("Processing Focus:"); color: Style.textDim; font.pixelSize: Style.body }
                    // All, lower, middle, low and high, higher: drawn as their curves.
                    Repeater {
                        model: [{ tip: qsTr("Focus on all frequencies"), path: "M2 9 H22" },
                                { tip: qsTr("Focus on lower frequencies"), path: "M2 4 H9 C12 4 12 14 15 14 H22" },
                                { tip: qsTr("Focus on middle frequencies"), path: "M2 14 C8 14 8 4 12 4 C16 4 16 14 22 14" },
                                { tip: qsTr("Focus on low and high frequencies"), path: "M2 4 C8 4 8 14 12 14 C16 14 16 4 22 4" },
                                { tip: qsTr("Focus on higher frequencies"), path: "M2 14 H9 C12 14 12 4 15 4 H22" }]
                        Rectangle {
                            required property var modelData
                            required property int index
                            width: 30
                            height: 22
                            radius: 3
                            color: editor.value("focus") === index ? Style.wash(0.25) : focusMouse.containsMouse ? Style.hover : "transparent"
                            Canvas {
                                anchors.centerIn: parent
                                width: 24; height: 18
                                property bool on: editor.value("focus") === index
                                onOnChanged: requestPaint()
                                onPaint: {
                                    const ctx = getContext("2d")
                                    ctx.reset()
                                    ctx.strokeStyle = on ? Style.accent : Style.textDim
                                    ctx.lineWidth = 2
                                    ctx.path = modelData.path
                                    ctx.stroke()
                                }
                            }
                            MouseArea { id: focusMouse; anchors.fill: parent; hoverEnabled: true; onClicked: editor.set("focus", index) }
                            PTip { text: modelData.tip; visible: focusMouse.containsMouse }
                        }
                    }
                }
                RowLayout {
                    spacing: 8
                    Text { text: qsTr("Amount:"); color: Style.textDim; font.pixelSize: Style.body }
                    Item {
                        Layout.fillWidth: true
                        height: 30
                        PSlider {
                            id: amountSlider
                            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                            from: 0; to: 100
                            value: editor.value("amount")
                            onMoved: editor.set("amount", Math.round(value))
                        }
                        Repeater {
                            model: [0, 50, 100]
                            Text {
                                required property real modelData
                                x: amountSlider.leftPadding + (amountSlider.availableWidth - 11) * modelData / 100 + 5.5 - width / 2
                                y: 0
                                text: modelData
                                color: Style.textFaint
                                font.pixelSize: 9
                            }
                        }
                    }
                    HotNumber {
                        value: editor.value("amount")
                        from: 0; to: 100; decimals: 0; suffix: " %"
                        onEdited: (v) => editor.set("amount", v)
                    }
                }
            }
            ColumnLayout {
                Layout.preferredWidth: 130
                Layout.fillHeight: true
                spacing: 8
                PCheckBox {
                    text: qsTr("Output Noise Only")
                    checked: editor.value("noiseOnly") >= 0.5
                    onToggled: editor.set("noiseOnly", checked ? 1 : 0)
                }
                GainFader {
                    Layout.fillHeight: true
                    Layout.alignment: Qt.AlignHCenter
                    key: "gain"
                    from: -24; to: 24
                    levels: editor.outputLevels
                }
            }
        }
    }

    // ---- Multiband Compressor ----------------------------------------------------------
    Component {
        id: multibandPanel
        ColumnLayout {
            id: mb
            spacing: 8
            readonly property var bandColors: ["#2f7d95", "#c8811f", "#6e9a2c", "#9a43a8"]
            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: 210
                spacing: 12
                Spectrum {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.rightMargin: 24
                    Layout.bottomMargin: 14
                    crossovers: [editor.value("low"), editor.value("mid"), editor.value("high")]
                    colors: mb.bandColors
                    thresholds: [editor.value("thresh1"), editor.value("thresh2"), editor.value("thresh3"), editor.value("thresh4")]
                    onThresholdMoved: (index, db) => editor.setBand("thresh", index + 1, db)
                    onCrossoverMoved: (index, hz) => {
                        const keys = ["low", "mid", "high"]
                        const limits = [[20, editor.value("mid") - 10], [editor.value("low") + 10, editor.value("high") - 10], [editor.value("mid") + 10, 18000]]
                        editor.set(keys[index], Math.max(limits[index][0], Math.min(limits[index][1], hz)))
                    }
                }
                ColumnLayout {
                    Layout.preferredWidth: 110
                    Layout.fillHeight: true
                    Text { text: qsTr("Output Gain"); color: Style.textDim; font.pixelSize: Style.small }
                    GainFader { Layout.fillHeight: true; Layout.minimumHeight: 150; key: "output"; levels: editor.outputLevels }
                }
            }
            RowLayout {
                spacing: 8
                Text { text: qsTr("Crossover:"); color: Style.textDim; font.pixelSize: Style.body }
                Repeater {
                    model: [["low", qsTr("Low:")], ["mid", qsTr("Mid:")], ["high", qsTr("High:")]]
                    RowLayout {
                        required property var modelData
                        spacing: 3
                        Text { text: modelData[1]; color: Style.textDim; font.pixelSize: Style.body }
                        HotNumber {
                            value: editor.value(modelData[0])
                            from: editor.param(modelData[0]) ? editor.param(modelData[0]).min : 20
                            to: editor.param(modelData[0]) ? editor.param(modelData[0]).max : 20000
                            decimals: 0; step: 5; suffix: " Hz"
                            onEdited: (v) => editor.set(modelData[0], v)
                        }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 6
                Repeater {
                    model: 4
                    Rectangle {
                        id: band
                        required property int index
                        readonly property string n: String(index + 1)
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        color: Style.panelAlt
                        border.color: Style.line
                        function setBand(key, v) { editor.setBand(key, index + 1, v) }
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 4
                            spacing: 4
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 20
                                color: mb.bandColors[band.index]
                                opacity: editor.value("bypass" + band.n) >= 0.5 ? 0.4 : 1
                                Row {
                                    anchors { right: parent.right; rightMargin: 2; verticalCenter: parent.verticalCenter }
                                    spacing: 1
                                    IconButton { implicitWidth: 18; height: 16; text: "S"; flat: false; checked: editor.value("solo" + band.n) >= 0.5; tip: qsTr("Solo Band"); onClicked: editor.set("solo" + band.n, checked ? 0 : 1) }
                                    IconButton { implicitWidth: 18; height: 16; text: "B"; flat: false; checked: editor.value("bypass" + band.n) >= 0.5; tip: qsTr("Bypass Band"); onClicked: editor.set("bypass" + band.n, checked ? 0 : 1) }
                                }
                            }
                            RowLayout {
                                Layout.fillHeight: true
                                Layout.alignment: Qt.AlignHCenter
                                spacing: 6
                                // Level in the band and its gain reduction.
                                DbMeter {
                                    Layout.fillHeight: true
                                    level: {
                                        const s = editor.spectrum
                                        if (!s || !s.length)
                                            return -90
                                        const lo = band.index === 0 ? 20 : editor.value(["low", "mid", "high"][band.index - 1])
                                        const hi = band.index === 3 ? 20000 : editor.value(["low", "mid", "high"][band.index])
                                        let peak = -90
                                        for (let i = 0; i < s.length; ++i) {
                                            const hz = 20 * Math.pow(1000, (i + 0.5) / s.length)
                                            if (hz >= lo && hz < hi)
                                                peak = Math.max(peak, s[i])
                                        }
                                        return peak
                                    }
                                }
                                Slider {
                                    id: threshSlider
                                    orientation: Qt.Vertical
                                    Layout.fillHeight: true
                                    from: -60; to: 0
                                    value: editor.value("thresh" + band.n)
                                    onMoved: band.setBand("thresh", Math.round(value * 10) / 10)
                                    handle: Rectangle {
                                        x: threshSlider.leftPadding + threshSlider.availableWidth / 2 - width / 2
                                        y: threshSlider.topPadding + threshSlider.visualPosition * (threshSlider.availableHeight - height)
                                        width: 12; height: 12; radius: 6
                                        color: threshSlider.pressed ? "white" : Style.textDim
                                    }
                                    background: Rectangle {
                                        x: threshSlider.leftPadding + threshSlider.availableWidth / 2 - 1
                                        y: threshSlider.topPadding
                                        width: 2; height: threshSlider.availableHeight
                                        color: Style.fieldBorder
                                    }
                                }
                                // Gain reduction, hanging down from the top.
                                Rectangle {
                                    Layout.fillHeight: true
                                    width: 6
                                    color: Style.meterWell
                                    Rectangle {
                                        width: parent.width
                                        height: parent.height * Math.min(1, (editor.reduction[band.index] || 0) / 24)
                                        color: Style.meterWarm
                                    }
                                }
                            }
                            GridLayout {
                                columns: 2
                                rowSpacing: 0
                                columnSpacing: 4
                                Layout.alignment: Qt.AlignHCenter
                                Repeater {
                                    model: [["thresh", qsTr("Thresh:"), " dB", 1], ["gain", qsTr("Gain:"), " dB", 1], ["ratio", qsTr("Ratio:"), ":1", 1],
                                            ["attack", qsTr("Attack:"), " ms", 0], ["release", qsTr("Release:"), " ms", 0]]
                                    Item {
                                        id: cell
                                        required property var modelData
                                        Layout.columnSpan: 2
                                        implicitWidth: 112
                                        implicitHeight: 18
                                        Text { anchors.right: number.left; anchors.rightMargin: 4; anchors.verticalCenter: parent.verticalCenter; text: cell.modelData[1]; color: Style.textDim; font.pixelSize: Style.small }
                                        HotNumber {
                                            id: number
                                            x: 58
                                            anchors.verticalCenter: parent.verticalCenter
                                            readonly property var def: editor.param(cell.modelData[0] + band.n)
                                            value: editor.value(cell.modelData[0] + band.n)
                                            from: def ? def.min : 0; to: def ? def.max : 100
                                            decimals: cell.modelData[3]; suffix: cell.modelData[2]
                                            step: def ? def.step : 1
                                            onEdited: (v) => band.setBand(cell.modelData[0], v)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                // Limiter and options.
                ColumnLayout {
                    Layout.preferredWidth: 126
                    Layout.fillHeight: true
                    spacing: 3
                    Text { text: qsTr("Limiter"); color: Style.textDim; font.pixelSize: Style.small }
                    IconButton {
                        implicitWidth: 22; text: "B"; flat: false
                        checked: editor.value("limitBypass") >= 0.5
                        tip: qsTr("Bypass Limiter")
                        onClicked: editor.set("limitBypass", checked ? 0 : 1)
                    }
                    Repeater {
                        model: [["limitThresh", qsTr("Thresh:"), " dB", 1], ["margin", qsTr("Margin:"), " dB", 1],
                                ["limitAttack", qsTr("Attack:"), " ms", 0], ["limitRelease", qsTr("Release:"), " ms", 0]]
                        RowLayout {
                            required property var modelData
                            spacing: 4
                            Text { Layout.preferredWidth: 52; horizontalAlignment: Text.AlignRight; text: modelData[1]; color: Style.textDim; font.pixelSize: Style.small }
                            HotNumber {
                                readonly property var def: editor.param(modelData[0])
                                value: editor.value(modelData[0])
                                from: def ? def.min : 0; to: def ? def.max : 100
                                decimals: modelData[3]; suffix: modelData[2]; step: def ? def.step : 1
                                onEdited: (v) => editor.set(modelData[0], v)
                            }
                        }
                    }
                    Text { Layout.topMargin: 8; text: qsTr("Options"); color: Style.textDim; font.pixelSize: Style.small }
                    PCheckBox { text: qsTr("Spectrum on Input"); checked: editor.value("spectrumInput") >= 0.5; onToggled: editor.set("spectrumInput", checked ? 1 : 0) }
                    PCheckBox { text: qsTr("Brickwall Limiter"); checked: editor.value("brickwall") >= 0.5; onToggled: editor.set("brickwall", checked ? 1 : 0) }
                    PCheckBox { text: qsTr("Link Band Controls"); checked: editor.value("link") >= 0.5; onToggled: editor.set("link", checked ? 1 : 0) }
                    Item { Layout.fillHeight: true }
                }
            }
        }
    }

    Component { id: eqPanel; EqEditorPanel { host: editor } }
    Component { id: dpPanel; DynamicsProcessingPanel { host: editor } }
    Component { id: knobDynamicsPanel; DynamicsPanel { host: editor } }
    Component { id: loudnessPanel; LoudnessPanel { host: editor } }

    // ---- Hard Limiter (Premiere Pro layout: Peak/True Peak, tick sliders, Link Channels, GR meter) ----
    Component {
        id: limiterPanel
        RowLayout {
            spacing: 16
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 12
                // Peak vs True Peak radio selector.
                RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    spacing: 20
                    PRadio {
                        objectName: "limiterPeakMode"
                        text: qsTr("Peak")
                        source: () => editor.value("truePeak") < 0.5
                        onClicked: editor.set("truePeak", 0)
                    }
                    PRadio {
                        objectName: "limiterTruePeakMode"
                        text: qsTr("True Peak")
                        source: () => editor.value("truePeak") >= 0.5
                        onClicked: editor.set("truePeak", 1)
                    }
                }
                // Premiere-style tick-marked slider row.
                component LimiterRow: RowLayout {
                    id: lrow
                    property string label
                    property string key
                    property real from: -100
                    property real to: 0
                    property real step: 0.1
                    property int decimals: 1
                    property string suffix: " dB"
                    property var ticks: []
                    Layout.fillWidth: true
                    spacing: 10
                    Text {
                        Layout.preferredWidth: 132
                        horizontalAlignment: Text.AlignRight
                        text: lrow.label
                        color: Style.text
                        font.family: Style.font
                        font.pixelSize: Style.body
                        renderType: Text.NativeRendering
                    }
                    Item {
                        Layout.fillWidth: true
                        implicitHeight: 34
                        Repeater {
                            model: lrow.ticks
                            Text {
                                required property real modelData
                                readonly property real frac: (modelData - lrow.from) / Math.max(1e-6, lrow.to - lrow.from)
                                x: lslider.leftPadding + (lslider.availableWidth - 14) * frac + 7 - width / 2
                                y: 0
                                text: modelData
                                color: Style.textDim
                                font.family: Style.font
                                font.pixelSize: 10
                                renderType: Text.NativeRendering
                            }
                        }
                        PSlider {
                            id: lslider
                            objectName: "fxSlider_" + lrow.key
                            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                            from: lrow.from; to: lrow.to
                            value: editor.value(lrow.key)
                            resetValue: editor.param(lrow.key) ? editor.param(lrow.key).defaultValue : NaN
                            onMoved: editor.set(lrow.key, Math.round(value / lrow.step) * lrow.step)
                        }
                    }
                    HotNumber {
                        objectName: "fxNumber_" + lrow.key
                        Layout.preferredWidth: 74
                        value: editor.value(lrow.key)
                        resetValue: editor.param(lrow.key) ? editor.param(lrow.key).defaultValue : NaN
                        from: lrow.from; to: lrow.to
                        decimals: lrow.decimals; step: lrow.step; suffix: lrow.suffix
                        onEdited: (v) => editor.set(lrow.key, v)
                    }
                }
                LimiterRow { label: qsTr("Maximum Amplitude:"); key: "ceiling"; from: -100; to: 0; step: 0.1; decimals: 1; suffix: " dB"; ticks: [-100, -80, -60, -40, -20, 0] }
                LimiterRow { label: qsTr("Input Boost:"); key: "inputBoost"; from: -100; to: 50; step: 0.1; decimals: 1; suffix: " dB"; ticks: [-100, -50, 0, 50] }
                LimiterRow { label: qsTr("Look-Ahead Time:"); key: "lookahead"; from: 0; to: 20; step: 0.1; decimals: 1; suffix: " ms"; ticks: [0, 4, 8, 12, 16, 20] }
                LimiterRow { label: qsTr("Release Time:"); key: "release"; from: 1; to: 1000; step: 1; decimals: 0; suffix: " ms"; ticks: [1, 250, 500, 750, 1000] }
                RowLayout {
                    Layout.leftMargin: 142
                    spacing: 16
                    PCheckBox {
                        objectName: "limiterLink"
                        text: qsTr("Link Channels")
                        source: () => editor.value("link") >= 0.5
                        onToggled: editor.set("link", checked ? 1 : 0)
                    }
                    PCheckBox {
                        objectName: "limiterMakeup"
                        text: qsTr("Apply Makeup Gain")
                        source: () => editor.value("makeup") >= 0.5
                        onToggled: editor.set("makeup", checked ? 1 : 0)
                    }
                }
                Item { Layout.fillHeight: true }
            }
            // Gain Reduction + Output Level meters on the right.
            ColumnLayout {
                Layout.preferredWidth: 64
                Layout.fillHeight: true
                spacing: 4
                Text { Layout.alignment: Qt.AlignHCenter; text: qsTr("GR"); color: Style.textDim; font.pixelSize: Style.small; renderType: Text.NativeRendering }
                RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.fillHeight: true
                    spacing: 5
                    Rectangle {
                        Layout.fillHeight: true
                        width: 10
                        color: Style.meterWell
                        border.color: Style.line
                        Rectangle {
                            width: parent.width - 2
                            x: 1; y: 1
                            height: Math.max(0, (parent.height - 2) * Math.min(1, (editor.reduction[0] || 0) / 24))
                            color: Style.meterWarm
                        }
                    }
                    DbMeter { Layout.fillHeight: true; level: editor.outputLevels[0] }
                    DbMeter { Layout.fillHeight: true; level: editor.outputLevels[1] }
                }
                Text {
                    Layout.alignment: Qt.AlignHCenter
                    text: "-" + (editor.reduction[0] || 0).toFixed(1) + " dB"
                    color: Style.accentInk
                    font.pixelSize: Style.small
                    renderType: Text.NativeRendering
                }
            }
        }
    }

    // ---- DeEsser (Premiere Pro layout: interactive frequency band graph, Mode, Threshold, GR LED meter) ----
    Component {
        id: deesserPanel
        ColumnLayout {
            id: deess
            spacing: 10
            readonly property real centerHz: editor.value("frequency")
            readonly property real bwHz: Math.max(200, editor.value("bandwidth"))
            readonly property real loBand: Math.max(400, centerHz - bwHz / 2)
            readonly property real hiBand: Math.min(20000, centerHz + bwHz / 2)

            // Interactive sibilance band spectrum graph (20 Hz..20 kHz, 0..-120 dB).
            Item {
                id: deessGraph
                objectName: "deesserGraph"
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 200
                Layout.rightMargin: 30
                Layout.bottomMargin: 18
                function xOf(hz) { return width * Math.log(Math.max(20, Math.min(20000, hz)) / 20) / Math.log(1000) }
                function hzAt(x) { return 20 * Math.pow(1000, Math.max(0, Math.min(1, x / Math.max(1, width)))) }
                function yOf(db) { return height * Math.max(0, Math.min(1, -db / 120)) }

                Rectangle { anchors.fill: parent; color: "#4d554f"; border.color: Style.line }
                Canvas {
                    id: deessCanvas
                    anchors.fill: parent
                    renderStrategy: Canvas.Cooperative
                    property var spectrum: editor.spectrum
                    property real lo: deess.loBand
                    property real hi: deess.hiBand
                    property real thresh: editor.value("threshold")
                    onSpectrumChanged: requestPaint()
                    onLoChanged: requestPaint()
                    onHiChanged: requestPaint()
                    onThreshChanged: requestPaint()
                    onWidthChanged: requestPaint()
                    onHeightChanged: requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        // Subtle graph grid.
                        ctx.strokeStyle = Qt.rgba(0, 0, 0, 0.22)
                        ctx.lineWidth = 1
                        for (const hz of [30, 40, 60, 100, 200, 300, 500, 1000, 2000, 3000, 5000, 7000, 10000, 20000]) {
                            const x = Math.round(deessGraph.xOf(hz)) + 0.5
                            ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, height); ctx.stroke()
                        }
                        for (let d = -10; d >= -110; d -= 10) {
                            const y = Math.round(deessGraph.yOf(d)) + 0.5
                            ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke()
                        }
                        // Live spectrum under the sibilance window.
                        const s = spectrum
                        if (s && s.length > 1) {
                            ctx.fillStyle = Qt.rgba(0.18, 0.45, 0.72, 0.65)
                            ctx.beginPath()
                            ctx.moveTo(0, height)
                            for (let i = 0; i < s.length; ++i)
                                ctx.lineTo(width * (i + 0.5) / s.length, deessGraph.yOf(s[i]))
                            ctx.lineTo(width, height)
                            ctx.closePath()
                            ctx.fill()
                        }
                        // Highlighted dark sibilance detection band (Premiere Pro style).
                        const x0 = deessGraph.xOf(lo), x1 = deessGraph.xOf(hi)
                        ctx.fillStyle = Qt.rgba(0.06, 0.06, 0.07, 0.78)
                        ctx.fillRect(x0, 0, Math.max(4, x1 - x0), height)
                        // Band boundary lines.
                        ctx.strokeStyle = "#e0e0e0"
                        ctx.lineWidth = 2
                        ctx.beginPath()
                        ctx.moveTo(x0, 0); ctx.lineTo(x0, height)
                        ctx.moveTo(x1, 0); ctx.lineTo(x1, height)
                        ctx.stroke()
                        // Threshold reference line inside the sibilance window.
                        const ty = Math.round(deessGraph.yOf(editor.value("threshold"))) + 0.5
                        ctx.strokeStyle = Style.accent
                        ctx.lineWidth = 1.5
                        ctx.beginPath(); ctx.moveTo(x0, ty); ctx.lineTo(x1, ty); ctx.stroke()
                    }
                }
                // Drag center of band to move CenterFrequency; drag left/right edges to resize Bandwidth.
                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    preventStealing: true
                    property string mode: "" // "center", "left", "right"
                    property real startCenter: 5000
                    property real startBw: 3000
                    property real startX: 0
                    cursorShape: {
                        if (mode === "left" || mode === "right") return Qt.SizeHorCursor
                        if (mode === "center") return Qt.SizeAllCursor
                        const x0 = deessGraph.xOf(deess.loBand), x1 = deessGraph.xOf(deess.hiBand)
                        if (Math.abs(mouseX - x0) <= 6 || Math.abs(mouseX - x1) <= 6) return Qt.SizeHorCursor
                        if (mouseX >= x0 && mouseX <= x1) return Qt.OpenHandCursor
                        return Qt.ArrowCursor
                    }
                    onPressed: (e) => {
                        const x0 = deessGraph.xOf(deess.loBand), x1 = deessGraph.xOf(deess.hiBand)
                        startX = e.x
                        startCenter = deess.centerHz
                        startBw = deess.bwHz
                        if (Math.abs(e.x - x0) <= 7) mode = "left"
                        else if (Math.abs(e.x - x1) <= 7) mode = "right"
                        else mode = "center"
                        timeline.beginGesture()
                        if (mode === "center" && (e.x < x0 || e.x > x1))
                            editor.set("frequency", Math.round(Math.max(1000, Math.min(16000, deessGraph.hzAt(e.x)))))
                    }
                    onPositionChanged: (e) => {
                        if (!pressed)
                            return
                        const hz = deessGraph.hzAt(e.x)
                        if (mode === "center") {
                            editor.set("frequency", Math.round(Math.max(1000, Math.min(16000, hz))))
                        } else if (mode === "left") {
                            const hi = Math.min(20000, startCenter + startBw / 2)
                            const lo = Math.max(400, Math.min(hi - 200, hz))
                            editor.set("frequency", Math.round(Math.max(1000, Math.min(16000, (lo + hi) / 2))))
                            editor.set("bandwidth", Math.round(Math.max(200, Math.min(10000, hi - lo))))
                        } else if (mode === "right") {
                            const lo = Math.max(400, startCenter - startBw / 2)
                            const hi = Math.max(lo + 200, Math.min(20000, hz))
                            editor.set("frequency", Math.round(Math.max(1000, Math.min(16000, (lo + hi) / 2))))
                            editor.set("bandwidth", Math.round(Math.max(200, Math.min(10000, hi - lo))))
                        }
                    }
                    onReleased: { timeline.endGesture(); mode = "" }
                    onCanceled: { timeline.endGesture(); mode = "" }
                }
                // Hz labels along bottom.
                Repeater {
                    model: [["Hz", 20], ["30", 30], ["40", 40], ["60", 60], ["100", 100], ["200", 200], ["300", 300], ["500", 500],
                            ["1k", 1000], ["2k", 2000], ["3k", 3000], ["5k", 5000], ["7k", 7000], ["10k", 10000], ["20k", 20000]]
                    Text {
                        required property var modelData
                        x: Math.max(0, deessGraph.xOf(modelData[1]) - width / 2)
                        y: deessGraph.height + 4
                        text: modelData[0]
                        color: [100, 1000, 10000].includes(modelData[1]) ? Style.text : Style.textDim
                        font.pixelSize: 10
                        font.bold: [100, 1000, 10000].includes(modelData[1])
                        renderType: Text.NativeRendering
                    }
                }
                // dB labels on right.
                Repeater {
                    model: [0, -20, -40, -60, -80, -100, -120]
                    Text {
                        required property real modelData
                        x: deessGraph.width + 5
                        y: deessGraph.yOf(modelData) - 6
                        text: modelData === 0 ? "dB" : modelData
                        color: Style.textDim
                        font.pixelSize: 10
                        renderType: Text.NativeRendering
                    }
                }
            }

            // Bottom controls + Gain Reduction LED meter (Premiere Pro layout).
            RowLayout {
                Layout.fillWidth: true
                spacing: 16
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    RowLayout {
                        spacing: 12
                        Text { Layout.preferredWidth: 112; horizontalAlignment: Text.AlignRight; text: qsTr("Mode:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
                        PRadio {
                            objectName: "deesserBroadband"
                            text: qsTr("Broadband")
                            source: () => editor.value("mode") >= 0.5
                            onClicked: editor.set("mode", 1)
                        }
                        PRadio {
                            objectName: "deesserMultiband"
                            text: qsTr("Multiband")
                            source: () => editor.value("mode") < 0.5
                            onClicked: editor.set("mode", 0)
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10
                        Text { Layout.preferredWidth: 112; horizontalAlignment: Text.AlignRight; text: qsTr("Threshold:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
                        Item {
                            Layout.fillWidth: true
                            implicitHeight: 32
                            Repeater {
                                model: [-80, -60, -40, -20, 0]
                                Text {
                                    required property real modelData
                                    x: deessThresh.leftPadding + (deessThresh.availableWidth - 14) * ((modelData + 80) / 80) + 7 - width / 2
                                    y: 0
                                    text: modelData
                                    color: Style.textDim
                                    font.pixelSize: 10
                                    renderType: Text.NativeRendering
                                }
                            }
                            PSlider {
                                id: deessThresh
                                objectName: "fxSlider_threshold"
                                anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                                from: -80; to: 0
                                value: editor.value("threshold")
                                resetValue: -30
                                onMoved: editor.set("threshold", Math.round(value * 2) / 2)
                            }
                        }
                        HotNumber {
                            Layout.preferredWidth: 68
                            value: editor.value("threshold")
                            from: -80; to: 0; step: 0.5; decimals: 1; suffix: " dB"
                            resetValue: -30
                            onEdited: (v) => editor.set("threshold", v)
                        }
                    }
                    RowLayout {
                        spacing: 12
                        Text { Layout.preferredWidth: 112; horizontalAlignment: Text.AlignRight; text: qsTr("Center Frequency:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
                        HotNumber {
                            objectName: "deesserCenterFreq"
                            value: editor.value("frequency")
                            from: 1000; to: 16000; step: 50; decimals: 0; suffix: " Hz"
                            resetValue: 5000
                            onEdited: (v) => editor.set("frequency", v)
                        }
                        Text { Layout.leftMargin: 12; text: qsTr("Bandwidth:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
                        HotNumber {
                            objectName: "deesserBandwidth"
                            value: editor.value("bandwidth")
                            from: 200; to: 10000; step: 50; decimals: 0; suffix: " Hz"
                            resetValue: 3000
                            onEdited: (v) => editor.set("bandwidth", v)
                        }
                    }
                    RowLayout {
                        spacing: 12
                        Text { Layout.preferredWidth: 112; horizontalAlignment: Text.AlignRight; text: qsTr("Max Reduction:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
                        HotNumber {
                            value: editor.value("reduction")
                            from: 0; to: 30; step: 0.5; decimals: 1; suffix: " dB"
                            resetValue: 12
                            onEdited: (v) => editor.set("reduction", v)
                        }
                        PCheckBox {
                            Layout.leftMargin: 16
                            objectName: "deesserSibilanceOnly"
                            text: qsTr("Output Sibilance Only")
                            source: () => editor.value("listen") >= 0.5
                            onToggled: editor.set("listen", checked ? 1 : 0)
                        }
                    }
                }
                // Vertical segmented LED Gain Reduction meter (0 to -24 dB).
                ColumnLayout {
                    Layout.preferredWidth: 88
                    Layout.alignment: Qt.AlignTop
                    spacing: 4
                    Text { Layout.alignment: Qt.AlignHCenter; text: qsTr("Gain Reduction"); color: Style.textDim; font.pixelSize: Style.small; renderType: Text.NativeRendering }
                    RowLayout {
                        Layout.alignment: Qt.AlignHCenter
                        spacing: 4
                        Column {
                            spacing: 2
                            Repeater {
                                model: 16
                                Rectangle {
                                    required property int index
                                    readonly property real segDb: (index + 1) * 1.5
                                    readonly property bool lit: (editor.reduction[0] || 0) >= segDb - 0.5
                                    width: 16; height: 5; radius: 1
                                    color: lit ? (segDb > 12 ? Style.meterHot : Style.meterWarm) : Style.meterWell
                                    border.color: Style.line
                                }
                            }
                        }
                        Column {
                            height: 110
                            Repeater {
                                model: ["0", "-6", "-12", "-18", "-24"]
                                Text {
                                    required property string modelData
                                    height: 22
                                    text: modelData
                                    color: Style.textDim
                                    font.pixelSize: 9
                                    renderType: Text.NativeRendering
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // ---- Dynamics: transfer curve with a live dot, gain reduction history, controls ----
    Component {
        id: dynamicsPanel
        ColumnLayout {
            spacing: 8
            RowLayout {
                Layout.fillWidth: true
                Layout.preferredHeight: 170
                Layout.maximumHeight: 170
                spacing: 12
                // Input dB across, output dB up, both -60 to +6.
                Item {
                    id: curve
                    objectName: "dynamicsCurve"
                    Layout.preferredWidth: height
                    Layout.fillHeight: true
                    readonly property var inputs: Array.from({ length: 67 }, (_, i) => -60 + i)
                    // The settings map once per edit, not once per level tick.
                    readonly property var settingsMap: editor.fx ? editor.valueMap() : ({})
                    readonly property var outputs: editor.fx ? audioTap.transfer(editor.type, settingsMap, inputs) : []
                    readonly property real liveIn: Math.max(editor.inputLevels[0], editor.inputLevels[1])
                    readonly property real liveOut: {
                        const o = audioTap.transfer(editor.type, settingsMap, [liveIn])
                        return o.length ? o[0] : -90
                    }
                    function xOf(db) { return width * Math.max(0, Math.min(1, (db + 60) / 66)) }
                    function yOf(db) { return height * (1 - Math.max(0, Math.min(1, (db + 60) / 66))) }
                    onOutputsChanged: curveCanvas.requestPaint()
                    onWidthChanged: curveCanvas.requestPaint()
                    Rectangle { anchors.fill: parent; color: Style.gray(0.078); border.color: Style.line }
                    Canvas {
                        id: curveCanvas
                        anchors.fill: parent
                        renderStrategy: Canvas.Cooperative
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.reset()
                            ctx.strokeStyle = Style.line
                            ctx.lineWidth = 1
                            for (let d = -54; d <= 0; d += 6) {
                                const x = Math.round(curve.xOf(d)) + 0.5, y = Math.round(curve.yOf(d)) + 0.5
                                ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, height); ctx.stroke()
                                ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke()
                            }
                            ctx.strokeStyle = Style.fieldBorder
                            ctx.beginPath(); ctx.moveTo(curve.xOf(-60), curve.yOf(-60)); ctx.lineTo(curve.xOf(6), curve.yOf(6)); ctx.stroke()
                            const out = curve.outputs
                            if (!out.length)
                                return
                            ctx.strokeStyle = Style.meterWarm
                            ctx.lineWidth = 2
                            ctx.beginPath()
                            for (let i = 0; i < out.length; ++i) {
                                const x = curve.xOf(curve.inputs[i]), y = curve.yOf(out[i])
                                if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                            }
                            ctx.stroke()
                        }
                    }
                    Rectangle {
                        visible: curve.liveIn > -60
                        width: 8; height: 8; radius: 4
                        x: curve.xOf(curve.liveIn) - 4
                        y: curve.yOf(curve.liveOut) - 4
                        color: "white"
                    }
                    Text { x: 4; y: 2; text: qsTr("Out"); color: Style.textFaint; font.pixelSize: 9 }
                    Text { anchors { right: parent.right; bottom: parent.bottom; margins: 3 } text: qsTr("In"); color: Style.textFaint; font.pixelSize: 9 }
                }
                // Gain reduction over the last ten seconds, hanging from the top (0 to 24 dB).
                Item {
                    id: history
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    readonly property var values: (editor.historyRevision, editor.reductionHistory)
                    onValuesChanged: historyCanvas.requestPaint()
                    Connections { target: editor; function onHistoryRevisionChanged() { historyCanvas.requestPaint() } }
                    Rectangle { anchors.fill: parent; color: Style.gray(0.078); border.color: Style.line }
                    Canvas {
                        id: historyCanvas
                        anchors.fill: parent
                        renderStrategy: Canvas.Cooperative
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.reset()
                            ctx.strokeStyle = Style.line
                            for (let d = 6; d < 24; d += 6) {
                                const y = Math.round(height * d / 24) + 0.5
                                ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(width, y); ctx.stroke()
                            }
                            const v = history.values
                            if (!v.length)
                                return
                            const step = width / 149
                            const x0 = width - (v.length - 1) * step
                            ctx.fillStyle = Style.meterWarm
                            ctx.globalAlpha = 0.6
                            ctx.beginPath()
                            ctx.moveTo(x0, 0)
                            for (let i = 0; i < v.length; ++i)
                                ctx.lineTo(x0 + i * step, height * Math.min(1, Math.max(0, v[i]) / 24))
                            ctx.lineTo(width, 0)
                            ctx.closePath()
                            ctx.fill()
                        }
                    }
                    Text { anchors { left: parent.left; bottom: parent.bottom; margins: 3 } text: qsTr("Gain Reduction"); color: Style.textFaint; font.pixelSize: 9 }
                    Text {
                        anchors { right: parent.right; top: parent.top; margins: 3 }
                        text: (editor.reduction[0] || 0).toFixed(1) + " dB"
                        color: Style.textDim
                        font.pixelSize: Style.small
                    }
                }
            }
            RowLayout {
                visible: editor.type === "noiseGate"
                spacing: 8
                PButton {
                    text: qsTr("Set Threshold from Noise Floor")
                    enabled: !isNaN(editor.noiseFloor())
                    onClicked: editor.setGateFromNoise()
                }
                Text {
                    text: isNaN(editor.noiseFloor()) ? qsTr("Play the track for a few seconds to measure its noise floor.")
                                                     : qsTr("Noise floor: %1 dB").arg(editor.noiseFloor().toFixed(1))
                    color: Style.textDim
                    font.pixelSize: Style.small
                }
            }
            Loader {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 120
                sourceComponent: genericPanel
            }
        }
    }

    // ---- Every other effect: its controls in rows -------------------------------------
    Component {
        id: genericPanel
        Flickable {
            WheelScroller {}
            clip: true
            contentHeight: rows.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            Column {
                id: rows
                width: parent.width
                spacing: 4
                // DeHummer on a clip: learn the hum's base and harmonics from
                // the In/Out range (or the clip), as Get Noise Profile does.
                RowLayout {
                    objectName: "learnHumRow"
                    visible: editor.type === "dehummer" && editor.clipId > 0
                    width: rows.width
                    height: visible ? 24 : 0
                    spacing: 8
                    property string note: ""
                    PButton {
                        id: learnHumButton
                        objectName: "learnHum"
                        implicitHeight: 20
                        text: qsTr("Learn Hum")
                        // On a worker; noiseProfileCaptured says how it went.
                        property bool listening: false
                        enabled: !listening
                        onClicked: {
                            listening = timeline.captureNoiseProfileLater(editor.clipId, editor.effectIndex)
                            parent.note = listening ? qsTr("Listening…") : qsTr("No hum found: set In/Out over a part with hum")
                        }
                        Connections {
                            target: timeline
                            function onNoiseProfileCaptured(id, index, seconds) {
                                const button = learnHumButton
                                if (!button.listening || id !== editor.clipId || index !== editor.effectIndex)
                                    return
                                button.listening = false
                                button.parent.note = seconds > 0 ? qsTr("Learnt from %1 s").arg(seconds.toFixed(1))
                                                                 : qsTr("No hum found: set In/Out over a part with hum")
                            }
                        }
                    }
                    Text { Layout.fillWidth: true; text: parent.note; color: Style.textDim; font.pixelSize: Style.small; elide: Text.ElideRight }
                }
                // Spectral repair: the input spectrum, and over it the gain
                // each band gets right now (0 dB at the top line).
                Canvas {
                    objectName: "gainMask"
                    visible: editor.spectralType
                    width: rows.width
                    height: visible ? 110 : 0
                    readonly property var mask: editor.maskDb
                    onMaskChanged: if (visible) requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.fillStyle = Style.meterWell
                        ctx.fillRect(0, 0, width, height)
                        const zero = 12, yMask = (db) => zero + (height - zero - 2) * Math.min(1, -Math.min(0, db) / 48)
                        ctx.fillStyle = Style.textFaint
                        ctx.font = "9px '" + Style.font + "'"
                        for (const [hz, label] of [[100, "100"], [1000, "1k"], [10000, "10k"]]) {
                            const x = Math.log(hz / 20) / Math.log(1000) * width
                            ctx.fillRect(x, 0, 1, height)
                            ctx.fillText(label, x + 2, height - 3)
                        }
                        ctx.fillText(qsTr("Gain applied (0 to -48 dB)"), 3, 9)
                        ctx.fillRect(0, zero, width, 1)
                        const spec = editor.inputSpectrum, m = mask
                        if (spec.length > 1) {
                            ctx.beginPath()
                            ctx.moveTo(0, height)
                            for (let i = 0; i < spec.length; ++i)
                                ctx.lineTo((i + 0.5) / spec.length * width, height * (1 - Math.max(0, Math.min(1, (spec[i] + 90) / 90))))
                            ctx.lineTo(width, height)
                            ctx.closePath()
                            ctx.fillStyle = Qt.rgba(0.6, 0.6, 0.6, 0.25)
                            ctx.fill()
                        }
                        if (m.length > 1) {
                            ctx.strokeStyle = Style.accent
                            ctx.lineWidth = 2
                            ctx.beginPath()
                            for (let i = 0; i < m.length; ++i) {
                                const x = (i + 0.5) / m.length * width
                                if (i === 0) ctx.moveTo(x, yMask(m[i])); else ctx.lineTo(x, yMask(m[i]))
                            }
                            ctx.stroke()
                        }
                    }
                }
                // Noise Reduction: the captured noise print over frequency.
                Canvas {
                    id: printCanvas
                    objectName: "noisePrint"
                    readonly property string profile: {
                        if (editor.type !== "noiseReduction" || !editor.fx || !editor.fx.strings)
                            return ""
                        const s = editor.fx.strings.find(s => s.key === "profile")
                        return s && s.value ? String(s.value) : ""
                    }
                    readonly property var curve: profile !== "" ? audioTap.noiseProfileCurve(profile, 160) : []
                    visible: curve.length > 0
                    width: rows.width
                    height: visible ? 100 : 0
                    onCurveChanged: requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.fillStyle = Style.meterWell
                        ctx.fillRect(0, 0, width, height)
                        const c = curve
                        if (c.length < 2)
                            return
                        const top = Math.max(...c), bottom = top - 60
                        const yOf = (db) => height * (1 - Math.max(0, Math.min(1, (db - bottom) / 60)))
                        ctx.fillStyle = Style.textFaint
                        ctx.font = "9px '" + Style.font + "'"
                        for (const [hz, label] of [[100, "100"], [1000, "1k"], [10000, "10k"]]) {
                            const x = Math.log(hz / 20) / Math.log(1000) * width
                            ctx.fillRect(x, 0, 1, height)
                            ctx.fillText(label, x + 2, height - 3)
                        }
                        ctx.fillText(qsTr("Noise print"), 3, 11)
                        ctx.beginPath()
                        ctx.moveTo(0, height)
                        for (let i = 0; i < c.length; ++i)
                            ctx.lineTo(i / (c.length - 1) * width, yOf(c[i]))
                        ctx.lineTo(width, height)
                        ctx.closePath()
                        ctx.fillStyle = Qt.rgba(0.35, 0.55, 0.95, 0.45)
                        ctx.fill()
                    }
                }
                // Reverbs: the measured energy decay (the effect run on an
                // impulse), with the -60 dB line where RT60 is read.
                Canvas {
                    id: decayCanvas
                    objectName: "reverbDecay"
                    readonly property bool shown: ["reverb", "plateReverb", "springReverb", "gatedReverb", "shimmerReverb", "audacityReverb",
                                                   "surroundReverb", "convolutionReverb", "reverbLegacy"].includes(editor.type)
                    visible: shown
                    width: rows.width
                    height: shown ? 120 : 0
                    readonly property real span: Math.min(12, Math.max(1.5, (editor.value("decay") > 50 ? editor.value("decay") / 1000 : editor.value("decay") || 2) * 1.6))
                    property var curve: []
                    // Measured off the UI's back: at most every 150 ms while a slider moves.
                    Timer { id: decayMeasure; interval: 150; onTriggered: decayCanvas.curve = audioTap.decayCurve(editor.type, editor.valueMap(), decayCanvas.span, 120) }
                    Connections { target: editor; function onFxChanged() { if (decayCanvas.shown) decayMeasure.restart() } }
                    onShownChanged: if (shown) decayMeasure.restart()
                    onCurveChanged: requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.fillStyle = Style.meterWell
                        ctx.fillRect(0, 0, width, height)
                        const yOf = (db) => Math.min(height, -db / 80 * height)
                        ctx.strokeStyle = Style.line
                        ctx.beginPath(); ctx.moveTo(0, yOf(-60)); ctx.lineTo(width, yOf(-60)); ctx.stroke()
                        ctx.fillStyle = Style.textFaint
                        ctx.font = "9px '" + Style.font + "'"
                        ctx.fillText("-60 dB", 3, yOf(-60) - 3)
                        ctx.fillText(span.toFixed(1) + " s", width - 30, height - 3)
                        const c = curve
                        if (c.length < 2)
                            return
                        ctx.strokeStyle = Style.accent
                        ctx.lineWidth = 2
                        ctx.beginPath()
                        for (let i = 0; i < c.length; ++i) {
                            const x = i / (c.length - 1) * width, y = yOf(c[i])
                            if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                        }
                        ctx.stroke()
                        // RT60: where the curve crosses -60 dB.
                        const cross = c.findIndex(v => v <= -60)
                        if (cross > 0)
                            ctx.fillText(qsTr("RT60 %1 s").arg((cross / (c.length - 1) * span).toFixed(2)), 3, 12)
                    }
                }
                // Delays: where the repeats land and how loud, side by side
                // (left above the line, right below; both for mono taps).
                Canvas {
                    id: tapCanvas
                    objectName: "delayTaps"
                    readonly property bool shown: ["delay", "stereoDelay", "analogDelay", "multitapDelay", "audioEcho"].includes(editor.type)
                    visible: shown
                    width: rows.width
                    height: shown ? 120 : 0
                    property var taps: shown && editor.fx ? editor.delayTaps() : []
                    onTapsChanged: requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.fillStyle = Style.meterWell
                        ctx.fillRect(0, 0, width, height)
                        const list = taps
                        const span = Math.max(0.5, ...list.map(t => t.t)) * 1.05
                        const mid = height / 2
                        ctx.strokeStyle = Style.line
                        ctx.beginPath(); ctx.moveTo(0, mid); ctx.lineTo(width, mid); ctx.stroke()
                        ctx.fillStyle = Style.textFaint
                        ctx.font = "9px '" + Style.font + "'"
                        for (let s = 0; s <= span; s += span > 4 ? 1 : span > 1.5 ? 0.5 : 0.1) {
                            const x = s / span * width
                            ctx.fillRect(x, mid - 2, 1, 4)
                        }
                        ctx.fillText(span.toFixed(1) + " s", width - 30, height - 3)
                        for (const tap of list) {
                            const x = tap.t / span * width
                            const h = Math.max(0, (tap.db + 60) / 60) * (mid - 6)
                            ctx.fillStyle = Style.accent
                            if (tap.side <= 0)
                                ctx.fillRect(x - 1, mid - h, 3, h)
                            if (tap.side >= 0)
                                ctx.fillRect(x - 1, mid, 3, h)
                        }
                    }
                }
                // Distortion: its waveshaper, output against input, with
                // the straight line it bends away from.
                Canvas {
                    id: shapeCanvas
                    objectName: "distortionCurve"
                    visible: editor.type === "distortion"
                    width: Math.min(rows.width, 260)
                    height: visible ? 160 : 0
                    property var curve: {
                        if (!visible || !editor.fx)
                            return []
                        const xs = []
                        for (let i = 0; i <= 128; ++i)
                            xs.push(-1 + i / 64)
                        return audioTap.waveshape("distortion", editor.valueMap(), xs)
                    }
                    onCurveChanged: requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.fillStyle = Style.meterWell
                        ctx.fillRect(0, 0, width, height)
                        const xOf = (v) => (v + 1) / 2 * width, yOf = (v) => height * (1 - (Math.max(-1.2, Math.min(1.2, v)) + 1.2) / 2.4)
                        ctx.strokeStyle = Style.line
                        ctx.lineWidth = 1
                        ctx.beginPath(); ctx.moveTo(0, yOf(0)); ctx.lineTo(width, yOf(0)); ctx.moveTo(xOf(0), 0); ctx.lineTo(xOf(0), height); ctx.stroke()
                        ctx.strokeStyle = Style.textFaint
                        ctx.beginPath(); ctx.moveTo(xOf(-1), yOf(-1)); ctx.lineTo(xOf(1), yOf(1)); ctx.stroke()
                        const c = curve
                        if (c.length < 2)
                            return
                        ctx.strokeStyle = Style.accent
                        ctx.lineWidth = 2
                        ctx.beginPath()
                        for (let i = 0; i < c.length; ++i) {
                            const x = xOf(-1 + i / 64), y = yOf(c[i])
                            if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                        }
                        ctx.stroke()
                    }
                }
                // Phaser: the response of its all-pass cascade at the
                // sweep's current point, so the notches move as it plays.
                Canvas {
                    id: phaserCanvas
                    property bool previewing: true
                    Timer { id: previewStop; interval: 4000; running: true; onTriggered: phaserCanvas.previewing = false }
                    onVisibleChanged: if (visible) { previewing = true; previewStop.restart() }
                    Connections { target: editor; function onFxChanged() { phaserCanvas.previewing = true; previewStop.restart() } }
                    objectName: "phaserNotches"
                    visible: editor.type === "phaser"
                    width: Math.min(rows.width, 320)
                    height: visible ? 140 : 0
                    property real lfo: 0
                    property real cornerHz: 0
                    property int notchCount: 0
                    Timer {
                        interval: 33
                        repeat: true
                        // While the sound plays; stopped, for a few seconds after it
                        // shows or a setting changes (enough to see the sweep), not
                        // for as long as the window is open; never minimised.
                        running: phaserCanvas.visible && editor.visible && editor.visibility !== Window.Minimized
                                 && (program.playing || phaserCanvas.previewing)
                        onTriggered: {
                            const v = editor.valueMap()
                            phaserCanvas.lfo = (phaserCanvas.lfo + Math.max(0.01, v.rate || 0.3) * 0.033) % 1
                            phaserCanvas.requestPaint()
                        }
                    }
                    // |H| of the whole effect at hz: the cascade A^N inside
                    // the feedback loop, blended with the dry signal.
                    function response(v, a, hz) {
                        const fs = 48000, w = 2 * Math.PI * hz / fs
                        const cr = Math.cos(w), ci = -Math.sin(w)   // z^-1
                        // A = (a + z^-1) / (1 + a z^-1)
                        const nr = a + cr, ni = ci, dr = 1 + a * cr, di = a * ci
                        const dd = dr * dr + di * di
                        const ar = (nr * dr + ni * di) / dd, ai = (ni * dr - nr * di) / dd
                        let pr = 1, pi = 0
                        const stages = Math.max(1, Math.min(12, Math.round(v.stages || 1)))
                        for (let s = 0; s < stages; ++s) {
                            const r = pr * ar - pi * ai
                            pi = pr * ai + pi * ar
                            pr = r
                        }
                        const fb = Math.max(-0.95, Math.min(0.95, (v.feedback || 0) / 100))
                        const qr = 1 - fb * pr, qi = -fb * pi, qd = qr * qr + qi * qi
                        const tr = (pr * qr + pi * qi) / qd, ti = (pi * qr - pr * qi) / qd
                        const k = (v.intensity === undefined ? 100 : v.intensity) / 100
                        const mix = (v.mix === undefined ? 100 : v.mix) / 100
                        const hr = (1 + k * tr) / (1 + k), hi = k * ti / (1 + k)
                        const or_ = 1 - mix + mix * hr, oi = mix * hi
                        return Math.sqrt(or_ * or_ + oi * oi)
                    }
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.fillStyle = Style.meterWell
                        ctx.fillRect(0, 0, width, height)
                        if (!editor.fx)
                            return
                        const v = editor.valueMap()
                        const p = lfo + (v.startPhase || 0) / 360
                        const triangle = (v.wave || 0) >= 0.5
                        const wave = triangle ? 1 - Math.abs(2 * (p - Math.floor(p)) - 1) : 0.5 + 0.5 * Math.sin(2 * Math.PI * p)
                        const upper = Math.max(20, Math.min(21600, v.upper || 3000))
                        const hz = upper * Math.pow(2, -(v.depth || 0) / 100 * 5 * (1 - wave))
                        cornerHz = hz
                        const t = Math.tan(Math.PI * Math.min(hz, 21600) / 48000), a = (t - 1) / (t + 1)
                        const lo = Math.log(20), hi = Math.log(20000)
                        const xOf = (f) => (Math.log(f) - lo) / (hi - lo) * width
                        const yOf = (db) => height * (6 - Math.max(-36, Math.min(6, db))) / 42
                        ctx.strokeStyle = Style.line
                        ctx.lineWidth = 1
                        ctx.beginPath()
                        for (const f of [100, 1000, 10000]) { ctx.moveTo(xOf(f), 0); ctx.lineTo(xOf(f), height) }
                        ctx.moveTo(0, yOf(0)); ctx.lineTo(width, yOf(0))
                        ctx.stroke()
                        ctx.strokeStyle = Style.accent
                        ctx.lineWidth = 2
                        ctx.beginPath()
                        let prev = 0, falling = false, notches = 0
                        for (let i = 0; i <= width; i += 2) {
                            const f = Math.exp(lo + i / width * (hi - lo))
                            const g = response(v, a, f), db = 20 * Math.log(Math.max(1e-6, g)) / Math.LN10
                            if (i > 0 && db > prev && falling && prev < -6)
                                ++notches
                            if (i > 0)
                                falling = db < prev
                            prev = db
                            if (i === 0) ctx.moveTo(i, yOf(db)); else ctx.lineTo(i, yOf(db))
                        }
                        ctx.stroke()
                        notchCount = notches
                        ctx.fillStyle = Style.textFaint
                        ctx.font = "10px '" + Style.font + "'"
                        ctx.fillText(Math.round(hz) + " Hz", 4, 12)
                    }
                }
                RowLayout {
                    objectName: "stereoCorrelation"
                    visible: editor.stereoType
                    width: rows.width
                    height: visible ? 26 : 0
                    spacing: 8
                    Text { Layout.preferredWidth: 140; text: qsTr("Correlation"); color: Style.text; font.pixelSize: Style.body }
                    Repeater {
                        model: [[qsTr("In"), 0], [qsTr("Out"), 1]]
                        RowLayout {
                            required property var modelData
                            readonly property real value: editor.correlation[modelData[1]] || 0
                            Layout.fillWidth: true
                            spacing: 4
                            Text { text: parent.modelData[0]; color: Style.textDim; font.pixelSize: Style.small }
                            Rectangle {
                                Layout.fillWidth: true
                                Layout.preferredHeight: 8
                                color: Style.meterWell
                                border.color: Style.line
                                Rectangle { x: parent.width / 2; width: 1; height: parent.height; color: Style.textFaint }
                                Rectangle {
                                    readonly property real at: (parent.parent.value + 1) / 2 * parent.width
                                    x: Math.min(at, parent.width / 2)
                                    width: Math.max(2, Math.abs(at - parent.width / 2))
                                    height: parent.height
                                    color: parent.parent.value < 0 ? Style.danger : Style.meterOk
                                }
                            }
                            Text { text: parent.value.toFixed(2); color: Style.text; font.pixelSize: Style.small; Layout.preferredWidth: 32 }
                        }
                    }
                }
                // Goniometer: the output's left/right as a Lissajous figure,
                // mono a vertical line, wide a cloud, out of phase sideways.
                Canvas {
                    id: goniometer
                    objectName: "goniometer"
                    visible: editor.stereoType
                    width: visible ? 150 : 0
                    height: visible ? 150 : 0
                    readonly property var points: editor.scopePoints
                    onPointsChanged: if (visible) requestPaint()
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.reset()
                        ctx.fillStyle = Style.meterWell
                        ctx.fillRect(0, 0, width, height)
                        const cx = width / 2, cy = height / 2, r = width / 2 - 4
                        ctx.strokeStyle = Style.line
                        ctx.lineWidth = 1
                        ctx.beginPath()
                        ctx.moveTo(cx, 0); ctx.lineTo(cx, height)
                        ctx.moveTo(0, cy); ctx.lineTo(width, cy)
                        ctx.moveTo(cx - r * 0.7, cy - r * 0.7); ctx.lineTo(cx + r * 0.7, cy + r * 0.7)
                        ctx.moveTo(cx + r * 0.7, cy - r * 0.7); ctx.lineTo(cx - r * 0.7, cy + r * 0.7)
                        ctx.stroke()
                        ctx.fillStyle = Style.textFaint
                        ctx.font = "9px '" + Style.font + "'"
                        ctx.fillText("L", 4, 12)
                        ctx.fillText("R", width - 10, 12)
                        ctx.fillText("M", cx + 3, 10)
                        const p = points
                        ctx.fillStyle = Style.accent
                        ctx.globalAlpha = 0.6
                        for (let i = 0; i + 1 < p.length; i += 2)
                            ctx.fillRect(cx + Math.max(-1, Math.min(1, p[i])) * r, cy - Math.max(-1, Math.min(1, p[i + 1])) * r, 1.5, 1.5)
                    }
                }
                RowLayout {
                    objectName: "monoCompatibility"
                    visible: editor.modulationType
                    width: rows.width
                    height: visible ? 22 : 0
                    spacing: 8
                    readonly property bool risky: editor.monoLoss > 4.5
                    Text { Layout.preferredWidth: 140; text: qsTr("Mono sum"); color: Style.text; font.pixelSize: Style.body }
                    Text {
                        Layout.fillWidth: true
                        text: parent.risky ? qsTr("%1 dB quieter in mono: the copies cancel, lower Spread or Feedback").arg(editor.monoLoss.toFixed(1))
                                           : qsTr("%1 dB quieter in mono: safe").arg(editor.monoLoss.toFixed(1))
                        color: parent.risky ? Style.danger : Style.textDim
                        font.pixelSize: Style.small
                        elide: Text.ElideRight
                    }
                }
                // Keyed by the effect and its row count, rows reading their
                // entry: a fresh params array each refresh (every edit, so
                // every step of a drag) destroyed and rebuilt every row,
                // the slider being dragged with it, so drags stuck.
                Repeater {
                    model: editor.paramCount
                    Item {
                        id: paramRow
                        required property int index
                        readonly property var modelData: editor.fx && editor.fx.params[index] ? editor.fx.params[index] : editor.emptyParam
                        width: rows.width
                        height: 26
                        // Right-click: Safe During Write (amber label when on).
                        MouseArea {
                            anchors.fill: parent
                            z: 10
                            acceptedButtons: Qt.RightButton
                            enabled: !editor.clipId && paramRow.modelData.animatable
                            onClicked: editor.openSafeMenu(paramRow.modelData.key)
                        }
                        RowLayout {
                            anchors.fill: parent
                            spacing: 8
                            Text {
                                Layout.preferredWidth: 140
                                text: modelData.label
                                color: editor.isSafe(modelData.key) ? "#e3b65a" : Style.text
                                font.pixelSize: Style.body
                                elide: Text.ElideRight
                            }
                            PComboBox {
                                visible: modelData.choices.length > 0
                                Layout.fillWidth: true
                                boxed: true
                                model: modelData.choices
                                currentIndex: modelData.value
                                onActivated: (index) => editor.set(modelData.key, index)
                            }
                            PCheckBox {
                                visible: modelData.choices.length === 0 && !modelData.animatable && modelData.min === 0 && modelData.max === 1
                                checked: modelData.value >= 0.5
                                onToggled: editor.set(modelData.key, checked ? 1 : 0)
                            }
                            PSlider {
                                objectName: "fxSlider_" + modelData.key
                                visible: modelData.choices.length === 0 && (modelData.animatable || modelData.max - modelData.min > 1)
                                Layout.fillWidth: true
                                from: modelData.min; to: modelData.max
                                value: modelData.value
                                resetValue: modelData.defaultValue !== undefined ? modelData.defaultValue : NaN
                                onMoved: editor.set(modelData.key, Math.round(value / modelData.step) * modelData.step)
                            }
                            HotNumber {
                                visible: modelData.choices.length === 0 && (modelData.animatable || modelData.max - modelData.min > 1)
                                Layout.preferredWidth: 64
                                value: modelData.value
                                resetValue: modelData.defaultValue !== undefined ? modelData.defaultValue : NaN
                                from: modelData.min; to: modelData.max
                                decimals: modelData.decimals; step: modelData.step; suffix: modelData.suffix
                                onEdited: (v) => editor.set(modelData.key, v)
                            }
                        }
                    }
                }
                // Files the effect reads (Convolution Reverb's impulse).
                Repeater {
                    model: editor.fx && editor.fx.strings ? editor.fx.strings.filter(s => s.kind === "file") : []
                    RowLayout {
                        required property var modelData
                        width: rows.width
                        height: 26
                        spacing: 8
                        Text { Layout.preferredWidth: 140; text: modelData.label; color: Style.text; font.pixelSize: Style.body }
                        Text {
                            Layout.fillWidth: true
                            text: modelData.value ? String(modelData.value).split(/[\\/]/).pop() : qsTr("None")
                            color: modelData.value ? Style.text : Style.textFaint
                            font.pixelSize: Style.body
                            elide: Text.ElideMiddle
                        }
                        PButton {
                            implicitHeight: 22
                            text: qsTr("Load…")
                            onClicked: win.openFiles("effectFile:" + (editor.clipId ? editor.clipId + ":" + editor.effectIndex : "t" + editor.track + ":" + editor.slot)
                                                     + ":" + modelData.key, qsTr("Load Impulse"), false, qsTr("Audio files"),
                                                     ["*.wav", "*.aif", "*.aiff", "*.flac", "*.mp3", "*.ogg"])
                        }
                    }
                }
            }
        }
    }

    PromptDialog { id: presetPrompt }
}
