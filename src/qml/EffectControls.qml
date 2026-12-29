import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Effect Controls, as in Premiere: the selected clip's video effects, then
// its linked audio clip's, each property with a stopwatch, value, keyframe
// navigator and reset on the left and its keyframes on a lane to the right.
Item {
    id: controls
    // This panel's window, for its icons (Icon.hostWindow): a clip with many
    // effects has hundreds, each its own window watcher, and dropping one
    // as its block went searched all of the window's connections.
    readonly property var hostWindow: Window.window
    readonly property var transitionPick: Ui.selectedTransition
    readonly property int videoId: timeline.firstSelectedVideo
    readonly property int audioId: timeline.firstSelectedAudio
    property var videoClip: ({})
    // Channel Map: Re-map… on an audio effect.
    ChannelMapDialog { id: channelMapDialog; objectName: "channelMapDialog" }
    readonly property var channelMap: channelMapDialog
    // Play Audio: the selected clip's audio alone, from the playhead when
    // it's over the clip, else from its start; again stops it.
    function playAudio() {
        if (!audioId || prefs.ecAudioPlayback === false)
            return false
        if (program.playing && program.auditioning() === audioId) {
            program.pause()
            return true
        }
        const c = timeline.clip(audioId)
        const from = program.position >= c.start && program.position < c.start + c.length ? program.position : c.start
        program.auditionClip(audioId, from, c.start + c.length, prefs.ecLoopAudio === true)
        return true
    }
    property var audioClip: ({})
    property var collapsed: ({})
    // Where the properties end and the keyframe lanes begin, as a share of
    // the width: dragged on the line between them, kept in the settings.
    property real split: typeof prefs.ecSplit === "number" ? prefs.ecSplit : 0.6
    // Show/Hide Timeline View: without it the properties take the width.
    property bool timelineView: true
    // The sequence markers that fall inside the clip, for the time ruler.
    readonly property var laneMarkers: timeline.markers.filter(m => m.frame >= clipStart && m.frame < clipStart + clipLength)
    // The clip's own markers (at: their sequence frame), to time a graphic's
    // animation against, as Premiere 25's Effect Controls shows them.
    readonly property var laneClipMarkers: {
        const c = videoId ? videoClip : audioClip
        const from = c && c.markers ? c.markers : []
        // The same list while the clip's markers are the same object (a
        // playhead step hands out a new clip around them): the ruler's
        // markers aren't remade on every step.
        const memo = markerMemo
        if (memo.from === from && memo.start === clipStart && memo.length === clipLength)
            return memo.list
        const list = from.filter(m => m.at >= clipStart && m.at < clipStart + clipLength)
        memo.from = from
        memo.start = clipStart
        memo.length = clipLength
        memo.list = list
        return list
    }
    // Written in place: the binding above reads it, a new object would loop.
    readonly property var markerMemo: ({})
    // The keyframe area shows while the panel has room for it beside the
    // properties; a narrow panel gives the properties the whole width.
    // Squeezed, it pushed the property column out of sight but for its
    // reset buttons.
    readonly property bool lanesShown: timelineView && width >= 330 + 140 + 14
    readonly property real leftWidth: lanesShown ? Math.max(330, Math.min(width * split, width - 140 - 14)) : width - 14
    readonly property real laneWidth: lanesShown ? Math.max(40, width - leftWidth - 14) : 0
    readonly property var anyClip: videoId ? videoClip : audioClip
    // anyClip is a new object on every playhead step over keyframes; these
    // notify only when they change, so the chips' labels don't re-run.
    readonly property string clipName: anyClip.name || ""
    readonly property bool clipIsVideo: anyClip.isVideo === true
    // The Master chip: the master clip's effects (every clip of the media
    // gets them) instead of this clip's own.
    property bool masterMode: false
    readonly property string masterPath: anyClip.kind === "media" ? (anyClip.path || "") : ""
    property var masterList: []
    function refreshMaster() { masterList = masterMode && masterPath ? timeline.masterEffects(masterPath) : [] }
    onMasterModeChanged: { refreshMaster(); syncFxModels() }
    onMasterPathChanged: { if (!masterPath) masterMode = false; refreshMaster() }
    Connections { target: timeline; function onChanged() { if (controls.masterMode) controls.refreshMaster() } }
    // Pin to Clip (the panel menu): the lane spans the clip; unpinned, the
    // whole sequence, so keys line up with the timeline.
    property bool pinned: true
    property bool snapKeys: true
    property bool onlyKeyframed: false   // Filter Properties: keyframed only
    // Search (the field beside the filter): only the effects and properties
    // whose name has the text show. An effect that matches by its own name
    // keeps all its properties; searching opens every effect it finds in.
    property string search: ""
    readonly property string needle: search.trim().toLowerCase()
    function rowName(r) {
        const p = r.param || (r.params && r.params.length ? r.params[0] : null)
        return String(r.label || (p ? p.label : "") || "").toLowerCase()
    }
    property bool audioUnits: false      // Show Audio Time Units
    property var expanded: ({})          // properties twirled open to their graphs
    property var selectedEffect: null    // {clipId, index}: Remove Selected Effect, Effect Enabled
    // Every picked effect (Cmd or Shift-click adds, as in Premiere), the
    // last one also `selectedEffect`; Delete and Copy take them all.
    property var selectedEffects: []
    onSelectedEffectChanged: {
        // A Transform effect picked gets the Program Monitor's box.
        Ui.pickedEffect = selectedEffect
        // Picking an effect after Window > Effect Controls focused the
        // search field: Delete and Backspace go to the effect, not the field.
        if (selectedEffect && searchField.activeFocus)
            controls.forceActiveFocus()
        if (!selectedEffect)
            selectedEffects = []
        else if (!selectedEffects.some(e => e.clipId === selectedEffect.clipId && e.index === selectedEffect.index))
            selectedEffects = [selectedEffect]
    }
    function isEffectPicked(clipId, index) { return selectedEffects.some(e => e.clipId === clipId && e.index === index) }
    // The picked effects' indexes on the picked clip, for copy and delete.
    function pickedIndexes() {
        const pick = selectedEffect
        return pick ? selectedEffects.filter(e => e.clipId === pick.clipId).map(e => e.index) : []
    }
    // Particles' Sprite from a picture already in the project: one menu for
    // every Sprite row, its list read when it opens.
    property var spriteTarget: null
    function openSpriteMenu(target, item) {
        const pictures = /\.(png|jpe?g|webp|gif|bmp|tiff?|svg|heic|heif|avif|jxl|tga|ico|icns|psd|exr|dpx|jp2)$/i
        spriteMenu.stills = mediaPool.paths().filter(p => pictures.test(p))
        spriteTarget = target
        spriteMenu.popup(item, 0, item.height)
    }
    PMenu {
        id: spriteMenu
        property var stills: []
        PMenuItem { text: qsTr("No pictures in the project"); enabled: false; visible: spriteMenu.stills.length === 0; height: visible ? implicitHeight : 0 }
        Instantiator {
            model: spriteMenu.stills
            onObjectAdded: (index, object) => spriteMenu.insertItem(index + 1, object)
            onObjectRemoved: (index, object) => spriteMenu.removeItem(object)
            delegate: PMenuItem {
                required property var modelData
                text: String(modelData).split("/").pop()
                onTriggered: if (controls.spriteTarget) timeline.setString(controls.spriteTarget.clipId, controls.spriteTarget.index, "sprite", modelData)
            }
        }
    }
    // The effect heading's right-click menu: one for every heading.
    property Item menuHeader: null
    function openEffectMenu(header) {
        menuHeader = header
        effectMenu.popup()
    }
    PMenu {
        id: effectMenu
        readonly property var fx: controls.menuHeader ? controls.menuHeader.effectData : null
        readonly property int targetClip: controls.menuHeader ? controls.menuHeader.clipId : 0
        function presetTargets() {
            if (!fx)
                return []
            const picked = controls.selectedEffects.filter(e => e.clipId === targetClip).map(e => e.index)
            if (picked.length > 1 && picked.includes(fx.index))
                return picked
            return [fx.index]
        }
        PMenuItem {
            text: qsTr("Rename…")
            enabled: !!effectMenu.fx && controls.menuHeader.canToggle
            onTriggered: Ui.run("internal.renameEffect:" + effectMenu.targetClip + ":" + effectMenu.fx.index)
        }
        PMenuItem {
            text: qsTr("Save Preset…")
            enabled: !!effectMenu.fx && controls.menuHeader.canToggle
            onTriggered: Ui.run("internal.savePreset:" + effectMenu.targetClip + ":" + effectMenu.presetTargets().join(","))
        }
        PMenuSeparator {}
        PMenuItem {
            text: qsTr("Undo")
            enabled: timeline.canUndo
            onTriggered: timeline.undo()
        }
        PMenuSeparator {}
        PMenuItem {
            text: qsTr("Cut")
            enabled: !!effectMenu.fx && controls.menuHeader.removable
            onTriggered: { if (timeline.copyEffects(effectMenu.targetClip, effectMenu.presetTargets())) project.noteInternalCopy(); controls.menuHeader.removed() }
        }
        PMenuItem { text: qsTr("Copy"); enabled: !!effectMenu.fx; onTriggered: { if (timeline.copyEffects(effectMenu.targetClip, effectMenu.presetTargets())) project.noteInternalCopy() } }
        PMenuItem { text: qsTr("Paste"); enabled: timeline.hasEffectClipboard() && effectMenu.targetClip > 0; onTriggered: timeline.pasteEffects([effectMenu.targetClip]) }
        PMenuItem {
            text: qsTr("Clear")
            enabled: !!effectMenu.fx && controls.menuHeader.removable
            onTriggered: controls.menuHeader.removed()
        }
        PMenuSeparator {}
        PMenuItem {
            text: qsTr("Effect Enabled")
            checkable: true
            enabled: !!effectMenu.fx && controls.menuHeader.canToggle
            checked: !!effectMenu.fx && effectMenu.fx.enabled !== false
            onTriggered: timeline.setEffectEnabled(effectMenu.targetClip, effectMenu.fx.index, checked)
        }
        PMenuItem {
            objectName: "compareEffect"
            text: qsTr("Before/After This Effect")
            checkable: true
            enabled: !!effectMenu.fx && controls.menuHeader.canToggle
            checked: !!effectMenu.fx && program.compare && program.compareEffect.clip === effectMenu.targetClip
                     && program.compareEffect.index === effectMenu.fx.index
            onTriggered: {
                if (!checked) {
                    program.compare = false
                    return
                }
                Ui.compareSource = ""
                program.compareEffect = { clip: effectMenu.targetClip, index: effectMenu.fx.index, name: effectMenu.fx.name || "" }
                program.compare = true
            }
        }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Reset Effect"); enabled: !!effectMenu.fx; onTriggered: controls.menuHeader.reset() }
    }
    // Add or Remove Keyframe (the command): on the picked effect's keyframed
    // properties, else on every keyframed property of the clip, as one step.
    function toggleKeyAtPlayhead() {
        const id = selectedEffect ? selectedEffect.clipId : (videoId || timeline.selection[0] || 0)
        const clip = id ? timeline.clip(id) : null
        if (!clip)
            return false
        const effects = selectedEffect ? clip.effects.filter(e => e.index === selectedEffect.index) : clip.effects
        // Premiere's rule: if any keyframed property has no key here, add
        // keys to those; only when they all have one, remove them all
        // (toggling each on its own added some and removed others).
        const targets = []
        for (const fx of effects)
            for (const p of fx.params)
                if (p.animated)
                    targets.push({ index: fx.index, key: p.key, here: (p.keys || []).some(k => Math.abs(k.frame - program.position) < 0.5) })
        if (targets.length === 0)
            return false
        const missing = targets.filter(t => !t.here)
        timeline.beginGesture()
        for (const t of (missing.length > 0 ? missing : targets))
            timeline.toggleKey(id, t.index, t.key, program.position)
        timeline.endGesture()
        return true
    }
    readonly property real clipStart: pinned ? (anyClip.start || 0) : 0
    readonly property real clipLength: pinned ? Math.max(1, anyClip.length || 1) : Math.max(1, timeline.duration, (anyClip.start || 0) + (anyClip.length || 1))
    readonly property var selectedFx: {
        const pick = selectedEffect
        if (!pick)
            return null
        const c = pick.clipId === videoId ? videoClip : pick.clipId === audioId ? audioClip : null
        return c && c.effects ? c.effects.find(e => e.index === pick.index) || null : null
    }
    function removeSelectedEffect() {
        const fx = selectedFx
        if (!fx)
            return false
        const clipId = selectedEffect.clipId
        const clip = timeline.clip(clipId)
        // The last ones first, so the indexes still point at theirs.
        const doomed = pickedIndexes().filter(i => { const e = clip.effects.find(x => x.index === i); return e && !e.intrinsic }).sort((a, b) => b - a)
        if (doomed.length === 0)
            return false
        const removedBgRemove = doomed.some(i => { const e = clip.effects.find(x => x.index === i); return e && e.type === "bgRemove" })
        const removedMask = Ui.maskClip === clipId && doomed.includes(Ui.maskEffect)
        timeline.beginGesture()
        for (const i of doomed)
            timeline.removeEffect(clipId, i)
        timeline.endGesture()
        if (removedBgRemove && (Ui.tool === "matteInclude" || Ui.tool === "matteExclude"))
            Ui.tool = "select"
        if (removedMask) {
            Ui.pickMask(0, -1)
            if (Ui.maskDrawClip === clipId)
                Ui.maskDrawClip = 0
        }
        selectedEffect = null
        return true
    }
    function toggleSelectedEffect() {
        const fx = selectedFx
        if (fx)
            timeline.setEffectEnabled(selectedEffect.clipId, fx.index, !fx.enabled)
    }
    function toggleExpanded(key) {
        const next = Object.assign({}, expanded)
        next[key] = !next[key]
        expanded = next
    }

    // The shown clips' data. Every row binds to it, so it's replaced only
    // when it actually changed: an edit elsewhere in the sequence, or a
    // playhead move with no keyframes, leaves the panel alone. A hidden
    // panel catches up when it's shown.
    property string videoKey: ""
    property string audioKey: ""
    property bool stale: false
    function refresh() {
        if (!controls.visible && (videoId || audioId) && videoKey !== "") {
            stale = true
            return
        }
        stale = false
        // About a panel's height of rows made at once.
        rowBudget = firstBudget
        // Each assignment is skipped when nothing changed (Ui.shareClip
        // hands back the same object).
        const video = Ui.shareClip(videoId, program.position, videoClip)
        const audio = Ui.shareClip(audioId, program.position, audioClip)
        if (video !== videoClip)
            videoClip = video
        if (audio !== audioClip)
            audioClip = audio
        videoKey = "loaded"
        audioKey = "loaded"
    }
    // Compared without Object.keys() or closures: this runs for the edited
    // effect on every drag step, and each array it made was garbage.
    function sameRow(a, b) {
        if (!a || !b)
            return false
        let count = 0
        for (const k in b) {
            ++count
            const x = a[k], y = b[k]
            if (x === y)
                continue
            if (!Array.isArray(x) || !Array.isArray(y) || x.length !== y.length)
                return false
            for (let i = 0; i < x.length; ++i)
                if (x[i] !== y[i])
                    return false
        }
        for (const k in a)
            --count
        return count === 0
    }
    // Last time's array itself when every row is the same, so the rows'
    // bindings don't fire at all.
    function reuseRows(memo, rows) {
        const was = memo.last || []
        let same = was.length === rows.length
        for (let i = 0; i < rows.length; ++i) {
            if (sameRow(was[i], rows[i]))
                rows[i] = was[i]
            else
                same = false
        }
        if (same)
            return was
        memo.last = rows
        return rows
    }
    // The blocks, one row per effect in a ListModel kept in step with the
    // clip's effects by a diff of their types: adding, removing or moving
    // one effect makes or drops that block alone, and another clip with
    // the same effects keeps the blocks (their rows take the new values).
    // A Repeater counting the effects remade every block on each change
    // of the count (about 370 rows, half a second, on a heavy clip).
    readonly property var noFx: ({ params: [], strings: [], index: -1, type: "" })
    // `b` is `a` with only keyframed numbers moved (a playhead step), each
    // shown as a number: those param objects of `a` -> their new values.
    // Anything else (an edit, a value that shapes the rows, a toggle, a
    // choice, an audio effect drawing its response) is null: the block
    // takes the new effect.
    readonly property var shapingKeys: ["shiftCount", "emitter", "birthMode", "shape", "uniform", "points", "maskKind", "maskShape"]
    // The params a block's rows show as numbers, by key (kept with the rows).
    function shownNumbers(block) {
        if (block.shownFor !== block.rows) {
            const keys = {}
            for (const r of block.rows) {
                if (r.kind === "param" && r.param)
                    keys[r.param.key] = r.param
                else if (r.kind === "pair")
                    for (const p of r.params)
                        if (p)
                            keys[p.key] = p
            }
            block.shownKeys = keys
            block.shownFor = block.rows
        }
        return block.shownKeys
    }
    function valueStep(block, a, b) {
        if (!a || !b || a === noFx || b === noFx || !a.params || !b.params || a.params.length !== b.params.length
                || block.audioFx || a.type === "colorMode" || a.type === "colorMask")
            return null
        // Ui.shareClip's note: b is a with only these numbers moved.
        if (b.__base === a && b.__moved) {
            const shown = shownNumbers(block)
            for (const key in b.__moved) {
                const pa = shown[key]
                if (!pa || !pa.animated || shapingKeys.includes(key))
                    return null
            }
            return b.__moved
        }
        let fields = 0
        for (const k in b) {
            ++fields
            if (k !== "params" && k !== "strings" && a[k] !== b[k])
                return null
        }
        for (const k in a)
            --fields
        if (fields !== 0)
            return null
        const sa = a.strings || [], sb = b.strings || []
        if (sa.length !== sb.length)
            return null
        for (let i = 0; i < sa.length; ++i)
            if (sa[i] !== sb[i])
                return null
        let shown = null
        const live = {}
        for (let j = 0; j < a.params.length; ++j) {
            const pa = a.params[j], pb = b.params[j]
            if (pa === pb)
                continue
            if (!pa || !pb || !pa.animated || shapingKeys.includes(pa.key))
                return null
            let count = 0
            for (const k in pb) {
                ++count
                if (k !== "value" && pa[k] !== pb[k])
                    return null
            }
            for (const k in pa)
                --count
            if (count !== 0)
                return null
            if (!shown)
                shown = shownNumbers(block)
            if (shown[pa.key] !== pa)
                return null
            live[pa.key] = pb.value
        }
        return live
    }
    // held: the keys the model holds, so a sync reads no model.get() (an
    // object made per effect on every clip change).
    // leaving: the keys of the rows after held, blocks of the clip shown
    // before that are taken down a few rows at a time (trimSoon). Back on
    // that clip, its blocks are made anew in front of them: shown again, a
    // heavy clip's made rows all rebound at once (first frame 18 ms, 10 ms
    // made anew).
    ListModel { id: videoFxModel; property var held: []; property var leaving: [] }
    ListModel { id: audioFxModel; property var held: []; property var leaving: [] }
    function fxKeys(clipId, clip) {
        const out = []
        if (!clipId || masterMode)
            return out
        for (const e of clip.effects || [])
            out.push(e.type + "\u0001" + (e.instanceName || ""))
        return out
    }
    function syncFxModel(model, keys) {
        const old = model.held
        let head = 0
        while (head < old.length && head < keys.length && old[head] === keys[head])
            ++head
        let tail = 0
        while (tail < old.length - head && tail < keys.length - head && old[old.length - 1 - tail] === keys[keys.length - 1 - tail])
            ++tail
        const gone = old.length - head - tail, come = keys.length - head - tail
        if (gone === 0 && come === 0)
            return
        model.held = keys
        // One effect moved within the changed stretch (Move Up, a drag).
        if (gone === come && gone > 1) {
            const a = old.slice(head, head + gone), b = keys.slice(head, head + come)
            if (a[0] === b[b.length - 1] && a.slice(1).every((k, i) => k === b[i])) {
                model.move(head, head + gone - 1, 1)
                return
            }
            if (a[a.length - 1] === b[0] && a.slice(0, -1).every((k, i) => k === b[i + 1])) {
                model.move(head + gone - 1, head, 1)
                return
            }
        }
        // The last ones gone (another clip with fewer effects): hidden now
        // and taken down a few rows at a time. Removed at once, a heavy
        // clip's 14 blocks were one 50 ms stall of object deletion.
        if (gone > 0 && tail === 0 && come === 0) {
            model.leaving = old.slice(head).concat(model.leaving)
            // Clicking to and fro faster than they go: the oldest at once.
            const over = model.leaving.length - maxLeaving
            if (over > 0) {
                model.remove(model.count - over, over)
                model.leaving = model.leaving.slice(0, -over)
            }
            if (!trimTimer.running)
                trimTimer.start()
            return
        }
        if (gone > 0)
            model.remove(head, gone)
        for (let i = 0; i < come; ++i)
            model.insert(head + i, { k: keys[head + i] })
    }
    // Publish values after all inserts, removals and moves. Binding each
    // slot directly to effects[index] would briefly give every shifted
    // block its neighbour's rows, then rebuild them again at the new index.
    function syncBlocks(model, repeater, id, clip) {
        syncFxModel(model, fxKeys(id, clip))
        for (let i = 0; i < repeater.count; ++i) {
            const slot = repeater.itemAt(i)
            if (!slot)
                continue
            if (i >= model.held.length) {
                slot.leaving = true
                continue
            }
            const fx = (clip.effects || [])[i] || noFx
            if (slot.clipId !== id)
                slot.clipId = id
            if (slot.clipData !== clip)
                slot.clipData = clip
            if (slot.effect !== fx)
                slot.effect = fx
            if (!slot.initialized)
                slot.prepare(clip)
            else if (slot.item && rowBudget > 0 && slot.item.included)
                rowBudget -= 1 + (slot.item.open ? slot.item.rows.length : 0)
        }
    }
    function syncFxModels() {
        syncBlocks(videoFxModel, videoBlocks, videoId, videoClip)
        syncBlocks(audioFxModel, audioBlocks, audioId, audioClip)
    }
    onVideoClipChanged: { syncFxModels(); syncModifiedKeys() }
    onAudioClipChanged: { syncFxModels(); syncModifiedKeys() }

    // The shown effects' properties with an expression, loop or wiggle,
    // by "clipId:effectIndex". Replaced only when that list changes.
    property var modifiedKeys: ({})
    property string modifiedText: ""
    function syncModifiedKeys() {
        const next = {}
        let text = ""
        for (const [id, clip] of [[videoId, videoClip], [audioId, audioClip]]) {
            if (!id || masterMode)
                continue
            for (const e of clip.effects || []) {
                const keys = motionTools.modifiedKeys(id, e.index)
                if (keys.length > 0) {
                    next[id + ":" + e.index] = keys
                    text += id + ":" + e.index + "=" + keys.join(",") + ";"
                }
            }
        }
        if (text !== modifiedText) {
            modifiedText = text
            modifiedKeys = next
        }
    }
    Connections {
        target: timeline
        enabled: controls.visible
        function onHistoryChanged() { controls.syncModifiedKeys() }
    }

    // Defer the whole block below the first screen, including its header,
    // key summary and audio controls. Reserve its space until it loads.
    property int rowBudget: 0
    readonly property int firstBudget: Math.max(12, Math.ceil(height / 26) + 2)
    property var unmadeBlocks: []
    component EffectSlot: Loader {
        id: slot
        required property int index
        // Set with effect and clipData by syncBlocks, so a leaving block
        // keeps the clip it shows (bound to the selection, its rows were
        // all worked out again for the next clip, and again on coming back).
        property int clipId: 0
        property var clipData: ({})
        property var effect: controls.noFx
        property bool initialized: false
        property int estimatedHeight: 0
        property bool made: false
        // Past the shown clip's effects, being taken down (trimSoon):
        // clipped to no height, so nothing of it is drawn or clicked.
        // Hidden instead, every item in it took the visibility change
        // (10 ms more for a heavy clip's blocks).
        property bool leaving: false
        clip: leaving
        // Rows the block makes for now: a deferred block grows by a few
        // rows per makeSoon step, not all at once (a 96-row block took one
        // 30-50 ms step after a heavy clip's select).
        property int rowCap: controls.allRows
        active: made
        // Within a screen of the shown part of the list. Off it, the block
        // keeps the width and lane it had: a splitter drag or a window
        // resize re-laid every row, key and dot of every block, about
        // 1,000 key positions a step on a heavy clip.
        readonly property bool near: {
            if (leaving)
                return false
            const top = column.y + y - propertyFlick.contentY
            return top + height > -propertyFlick.height && top < 2 * propertyFlick.height
        }
        property real shownWidth: 0
        property real leftW: 0
        property real laneW: 0
        Binding on shownWidth { when: slot.near; value: slot.parent ? slot.parent.width : 0; restoreMode: Binding.RestoreNone }
        Binding on leftW { when: slot.near; value: controls.leftWidth; restoreMode: Binding.RestoreNone }
        Binding on laneW { when: slot.near; value: controls.laneWidth; restoreMode: Binding.RestoreNone }
        property var lanes: controls.laneView
        Binding on lanes { when: slot.near; value: controls.laneView; restoreMode: Binding.RestoreNone }
        width: shownWidth
        height: leaving ? 0 : item ? (item.included ? item.implicitHeight : 0) : estimatedHeight
        // Loader follows its item's implicit height once loaded.
        sourceComponent: EffectBlock {
            clipId: slot.clipId
            fxIn: slot.effect
            rowCap: slot.rowCap
            leftW: slot.leftW
            laneW: slot.laneW
            lanes: slot.lanes
            clipData: slot.clipData
            leaving: slot.leaving
        }
        function prepare(dataClip) {
            initialized = true
            const open = !controls.collapsed[clipId + ":" + effect.index]
            // Below the first screen, the space held is guessed from the
            // parameter count: its rows are worked out when it is made.
            const count = controls.rowBudget > 0 ? controls.rowsFor(effect, dataClip.effects).length
                                                 : (effect.params || []).length
            const units = 1 + (open ? count : 0)
            if (controls.rowBudget > 0 && (units <= controls.rowBudget || controls.rowBudget === controls.firstBudget)) {
                // A first block taller than the screen makes a screenful
                // of rows now and the rest in makeSoon steps.
                if (units > controls.rowBudget) {
                    rowCap = Math.max(controls.rowChunk, controls.rowBudget)
                    controls.unmadeBlocks.push(slot)
                    if (!makeTimer.running)
                        makeTimer.start()
                }
                controls.rowBudget -= units
                made = true
            } else {
                controls.rowBudget = 0
                estimatedHeight = units * 26
                controls.unmadeBlocks.push(slot)
                if (!makeTimer.running)
                    makeTimer.start()
            }
        }
    }
    readonly property int allRows: 1000000
    readonly property int rowChunk: 4
    // A block stays queued until all its rows are made.
    function makeSoon() {
        const started = Date.now()
        while (unmadeBlocks.length > 0 && Date.now() - started < 6) {
            const block = unmadeBlocks[0]
            if (!block || block.index < 0 || block.leaving) {
                unmadeBlocks.shift()
                continue
            }
            if (!block.made) {
                block.rowCap = rowChunk
                block.made = true
            } else {
                block.rowCap += rowChunk
            }
            if (!block.item || block.item.rowsWanted <= block.rowCap) {
                block.rowCap = allRows
                unmadeBlocks.shift()
            }
        }
        if (unmadeBlocks.length > 0)
            makeTimer.start()
    }
    // Every block made now (a script or test about to look for a row).
    function makeAll() {
        makeTimer.stop()
        while (unmadeBlocks.length > 0) {
            const block = unmadeBlocks.shift()
            if (block && block.index >= 0 && !block.leaving) {
                block.rowCap = allRows
                block.made = true
            }
        }
    }
    // One step of taking leaving blocks down, last first: a few rows, or
    // the emptied block itself. Their deletion runs after the step, so the
    // step is counted in rows, not timed.
    readonly property int trimRows: 8
    readonly property int maxLeaving: 48
    function trimSoon() {
        for (const [model, repeater] of [[videoFxModel, videoBlocks], [audioFxModel, audioBlocks]]) {
            if (model.leaving.length === 0)
                continue
            const slot = repeater.itemAt(model.count - 1)
            const shown = slot && slot.item ? Math.min(slot.rowCap, slot.item.rowsMade) : 0
            if (shown > 0) {
                slot.rowCap = Math.max(0, shown - trimRows)
            } else {
                model.remove(model.count - 1, 1)
                model.leaving = model.leaving.slice(0, -1)
            }
            trimTimer.start()
            return
        }
    }
    Timer { id: trimTimer; interval: 16; onTriggered: controls.trimSoon() }
    // A frame apart, so the panel shows its first screenful before the rest
    // is made (at 0 ms the ticks ran ahead of the first frame).
    Timer { id: makeTimer; interval: 16; onTriggered: controls.makeSoon() }
    onVisibleChanged: if (visible) { if (stale) refresh(); syncModifiedKeys() }
    // Linked video and audio change in the same selection notification.
    // Wait for both bindings to agree before building either section.
    function selectionChanged() {
        if (videoId === timeline.firstSelectedVideo && audioId === timeline.firstSelectedAudio) {
            resetView()
            refresh()
        }
    }
    onVideoIdChanged: selectionChanged()
    onAudioIdChanged: selectionChanged()
    function pruneSelection() {
        const pick = selectedEffect
        if (!pick)
            return
        const info = timeline.clipColorInfo(pick.clipId)
        if (!info || !info.clipId) {
            selectedEffect = null
            return
        }
        const c = !stale && pick.clipId === videoId ? videoClip
                : !stale && pick.clipId === audioId ? audioClip
                : timeline.clip(pick.clipId)
        const effects = c && c.effects ? c.effects : []
        if (!effects.some(e => e.index === pick.index)) {
            selectedEffect = null
            return
        }
        if (selectedEffects.length > 0) {
            const kept = selectedEffects.filter(e => {
                if (e.clipId === pick.clipId)
                    return effects.some(x => x.index === e.index)
                const ei = timeline.clipColorInfo(e.clipId)
                if (!ei || !ei.clipId)
                    return false
                const ec = timeline.clip(e.clipId)
                return ec && (ec.effects || []).some(x => x.index === e.index)
            })
            if (kept.length !== selectedEffects.length)
                selectedEffects = kept
        }
    }
    Connections {
        target: timeline
        function onChanged() { controls.refresh() }
        function onStateChanged() { controls.pruneSelection() }
        function onModelReset() { controls.pruneSelection() }
    }
    // A property's expression, loop and wiggle (ExpressionDialog.qml).
    ExpressionDialog { id: expressionDialog }
    // Values follow the playhead (for keyframes), no faster than needed.
    Connections { target: program; function onPositionChanged() { if ((controls.videoId || controls.audioId) && !refreshTimer.running) refreshTimer.start() } }
    Timer { id: refreshTimer; interval: program.playing ? 100 : 33; onTriggered: { controls.playhead = program.position; controls.refresh() } }
    // The playhead as the panel's values follow it (no faster than the
    // refresh): the rows' on-key and previous/next checks read this, not
    // the 60 Hz position, and only rows with keys read it at all.
    property real playhead: program.position

    // The part of the clip the lanes show, as fractions of it: the zoom
    // bar under the lanes narrows it, as in Premiere.
    property real viewStart: 0
    property real viewEnd: 1
    readonly property real viewSpan: Math.max(1e-6, viewEnd - viewStart)
    function resetView() { viewStart = 0; viewEnd = 1 }
    // The closest the lanes zoom: eight frames across (the whole clip when
    // shorter), so single keyframes can be picked apart.
    readonly property real leastSpan: Math.min(1, 8 / Math.max(1, clipLength))
    // Zooms the lanes by `factor` (over 1 is in) keeping the frame at lane
    // x `x` under it, as the timeline zooms about the pointer.
    function zoomLanes(factor, x) {
        if (laneWidth <= 0 || !(factor > 0))
            return
        const at = Math.max(0, Math.min(1, x / laneWidth))
        const frame = viewStart + at * viewSpan
        const span = Math.max(leastSpan, Math.min(1, viewSpan / factor))
        const start = Math.max(0, Math.min(1 - span, frame - at * span))
        viewStart = start
        viewEnd = start + span
    }
    // Moves the view along the clip by `dx` lane pixels.
    function panLanes(dx) {
        if (laneWidth <= 0 || viewSpan >= 1)
            return
        const start = Math.max(0, Math.min(1 - viewSpan, viewStart + dx / laneWidth * viewSpan))
        const span = viewSpan
        viewStart = start
        viewEnd = start + span
    }
    // Pinch, Alt or Ctrl (Cmd) + wheel zoom the lanes; a sideways swipe or
    // Shift + wheel pans them; an upright wheel is let through to scroll
    // the properties.
    component LaneZoom: Item {
        PinchHandler {
            target: null
            property real lastScale: 1
            onActiveChanged: lastScale = 1
            onActiveScaleChanged: {
                if (!active)
                    return
                controls.zoomLanes(activeScale / lastScale, centroid.position.x)
                lastScale = activeScale
            }
        }
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.NoButton
            // Wheel only: no cursor of its own over the keyframe area's.
            cursorShape: undefined
            onWheel: (wheel) => {
                const mods = wheel.modifiers
                const zoom = (mods & (Qt.AltModifier | Qt.ControlModifier)) !== 0
                const pixel = wheel.pixelDelta.x !== 0 || wheel.pixelDelta.y !== 0
                if (zoom) {
                    const d = pixel ? (wheel.pixelDelta.y || wheel.pixelDelta.x) * 0.01
                                    : (wheel.angleDelta.y || wheel.angleDelta.x) / 120 * Math.log(1.25)
                    if (d !== 0)
                        controls.zoomLanes(Math.exp(d), wheel.x)
                    wheel.accepted = true
                    return
                }
                const shift = (mods & Qt.ShiftModifier) !== 0
                const dx = pixel ? wheel.pixelDelta.x : wheel.angleDelta.x / 120 * 40
                const dy = pixel ? wheel.pixelDelta.y : wheel.angleDelta.y / 120 * 40
                if (shift && controls.viewSpan < 1) {
                    controls.panLanes(-(dy || dx))
                    wheel.accepted = true
                } else if (Math.abs(dx) > Math.abs(dy) && controls.viewSpan < 1) {
                    controls.panLanes(-dx)
                    wheel.accepted = true
                } else {
                    wheel.accepted = false
                }
            }
        }
    }
    onPinnedChanged: resetView()
    // The first and last frame the lanes show.
    readonly property real viewFirst: clipStart + viewStart * clipLength
    readonly property real viewFrames: viewSpan * clipLength
    function laneX(frame) { return laneXAt(frame, laneWidth) }
    function laneXAt(frame, width) { return ((frame - clipStart) / clipLength - viewStart) / viewSpan * width }
    // The lanes' view as one value, which a block holds while it is off
    // screen (EffectSlot.lanes): a zoom or another clip moved every key of
    // every block, those far below and those being taken down too.
    readonly property var laneView: ({ clipStart: clipStart, clipLength: clipLength, viewStart: viewStart, viewSpan: viewSpan })
    function laneXIn(view, frame, width) { return ((frame - view.clipStart) / view.clipLength - view.viewStart) / view.viewSpan * width }
    readonly property real lanePxPerFrame: laneWidth / viewFrames

    // Keyframe drag: picked keys preview at frame + keyDrag until release,
    // which moves them all as one undo step.
    property real keyDrag: 0
    property bool keyDragging: false
    property string keyHint: ""
    property point keyHintAt
    // Marquee over the lanes, in controls coordinates.
    property rect keyMarquee: Qt.rect(0, 0, 0, 0)
    signal keyMarqueeCommitted(rect area)
    // The keyframes a marquee covers, gathered here: an array handed through
    // a signal arrives as a copy, so the rows add to this one instead.
    property var marqueePicks: []
    // Every keyframe of a clip's effects, as selection entries (Select All).
    function allKeyEntries(clipId) {
        const list = []
        const clip = timeline.clip(clipId)
        for (const fx of clip.effects || [])
            for (const p of fx.params || [])
                for (const k of p.keys || [])
                    list.push({ clipId: clipId, index: fx.index, type: fx.type, key: p.key, frame: k.frame, value: k.value, interpolation: k.interpolation })
        return list
    }

    // Lands on the playhead when within 5 px of it.
    // Keyframes dragged with snapping on catch the playhead, the clip's
    // ends, the sequence In and Out, and the other (unpicked) keyframes, as
    // in Premiere, within 5 pixels.
    // Snaps a dragged keyframe to the playhead, the clip's ends, In/Out,
    // markers and the other keys: with Snap on, or while Shift is held (as
    // Premiere's Shift-drag), whatever Snap says.
    function snapKeyFrame(frame, force) {
        if (!snapKeys && !force)
            return frame
        let best = frame, bestDistance = 5 / Math.max(1e-6, lanePxPerFrame)
        const consider = (f) => {
            const d = Math.abs(frame - f)
            if (d < bestDistance) {
                bestDistance = d
                best = f
            }
        }
        consider(program.position)
        consider(clipStart)
        consider(clipStart + clipLength)
        if (timeline.inPoint >= 0)
            consider(timeline.inPoint)
        if (timeline.outPoint >= 0)
            consider(timeline.outPoint)
        for (const m of laneMarkers)
            consider(m.frame)
        for (const m of laneClipMarkers)
            consider(m.at)
        for (const pair of [[videoId, videoClip], [audioId, audioClip]]) {
            const c = pair[1]
            if (!pair[0] || !c || !c.effects)
                continue
            for (const e of c.effects)
                for (const p of e.params)
                    for (const k of p.keys || [])
                        if (!Ui.isKeySelected(pair[0], e.index, p.key, k.frame))
                            consider(k.frame)
        }
        return best
    }
    function finishKeyDrag() {
        const delta = keyDrag
        keyDrag = 0
        keyDragging = false
        keyHint = ""
        if (delta === 0 || Ui.selectedKeys.length === 0)
            return
        const applied = timeline.moveKeys(Ui.selectedKeys, delta)
        if (applied !== 0)
            Ui.selectedKeys = Ui.selectedKeys.map(k => Object.assign({}, k, { frame: k.frame + applied }))
    }
    function showKeyHint(text, item, x) {
        const p = item.mapToItem(controls, x, 0)
        keyHintAt = Qt.point(Math.max(4, Math.min(controls.width - 120, p.x + 12)), Math.max(0, p.y - 26))
        keyHint = text
    }
    function frameAtLane(x) { return Math.round(clipStart + Math.max(0, Math.min(1, viewStart + x / laneWidth * viewSpan)) * (clipLength - 1)) }
    // The playhead as the panel's time display shows it: the project's
    // display format, or with Show Audio Time Units the seconds then audio
    // samples at the sequence's rate or milliseconds (Project Settings > Audio Display
    // Format).
    function timeText(frame) {
        if (!audioUnits)
            return timeline.timecode(frame)
        const seconds = frame / timeline.fps
        const head = timeline.smpteTimecode(Math.floor(frame)).replace(/[:;]\d+$/, "")
        if (timeline.audioDisplayFormat === "ms")
            return head + "." + String(Math.round(seconds * 1000) % 1000).padStart(3, "0")
        const rate = timeline.sequenceSettings.audioRate || 48000
        return head + ":" + String(Math.round(seconds * rate) % rate).padStart(5, "0")
    }

    // A mask group's twirl key: Mask (1) keeps the key it always had.
    function maskGroupKey(clipId, index, slot) { return clipId + ":" + index + ":mask" + (slot > 1 ? slot : "") }
    // Mask heading menu: Copy / Paste and the rest, for the mask right-clicked.
    property int menuMaskClip: 0
    property int menuMaskEffect: -1
    property int menuMaskSlot: 1
    property bool menuMaskPaste: false
    // The clip's other effects that take masks, for Assign to Effect:
    // [{index, name}], read when the menu opens.
    property var menuMaskTargets: []
    function openMaskMenu(clipId, index, slot, item, x, y) {
        menuMaskClip = clipId
        menuMaskEffect = index
        menuMaskSlot = slot
        menuMaskPaste = timeline.hasCopiedMask()
        const fx = (timeline.clip(clipId).effects || [])
        menuMaskTargets = fx.filter(e => e.index !== index && e.params.some(q => q.key === "maskShape")).map(e => ({ index: e.index, name: e.type === "masks" ? qsTr("Unassigned") : e.name, type: e.type }))
        maskMenuLoader.active = true
        const p = item.mapToItem(controls, x, y)
        maskMenuLoader.item.popup(controls, p.x, p.y)
    }
    function renameMaskAt(clipId, index, slot) {
        renameMaskClip = clipId
        renameMaskEffect = index
        renameMaskSlot = slot
    }
    property int renameMaskClip: 0
    property int renameMaskEffect: -1
    property int renameMaskSlot: 0
    Loader {
        id: maskMenuLoader
        active: false
        sourceComponent: PMenu {
            objectName: "maskMenu"
            PMenuItem {
                text: qsTr("Rename")
                onTriggered: controls.renameMaskAt(controls.menuMaskClip, controls.menuMaskEffect, controls.menuMaskSlot)
            }
            PMenuItem {
                text: qsTr("Duplicate")
                onTriggered: {
                    const slot = timeline.duplicateMask(controls.menuMaskClip, controls.menuMaskEffect, controls.menuMaskSlot)
                    if (slot > 0)
                        Ui.pickMask(controls.menuMaskClip, controls.menuMaskEffect, slot)
                }
            }
            PMenuItem {
                text: qsTr("Delete")
                onTriggered: controls.deleteMask(controls.menuMaskClip, controls.menuMaskEffect, controls.menuMaskSlot)
            }
            PMenuSeparator {}
            PMenuItem {
                text: qsTr("Copy")
                onTriggered: timeline.copyMask(controls.menuMaskClip, controls.menuMaskEffect, controls.menuMaskSlot)
            }
            PMenuItem {
                text: qsTr("Paste")
                enabled: controls.menuMaskPaste
                onTriggered: {
                    const slot = timeline.pasteMask(controls.menuMaskClip, controls.menuMaskEffect)
                    if (slot > 0)
                        Ui.pickMask(controls.menuMaskClip, controls.menuMaskEffect, slot)
                }
            }
            PMenuSeparator {}
            // Premiere 26: a mask can be handed to Opacity, a blur, or any
            // other effect on the clip that takes masks.
            PMenuItem {
                objectName: "maskAssignOpacity"
                text: qsTr("Assign to Opacity")
                enabled: controls.menuMaskTargets.some(t => t.type === "opacity")
                onTriggered: controls.assignMask("opacity")
            }
            PMenuItem {
                objectName: "maskAssignBlur"
                text: qsTr("Assign to Blur")
                onTriggered: controls.assignMask("blur")
            }
            PMenu {
                title: qsTr("Assign to Effect")
                enabled: controls.menuMaskTargets.length > 0
                Repeater {
                    model: controls.menuMaskTargets.length
                    PMenuItem {
                        required property int index
                        readonly property var target: controls.menuMaskTargets[index] || ({})
                        text: target.name || ""
                        onTriggered: controls.assignMask(target.index)
                    }
                }
            }
        }
    }
    function assignMask(target) {
        const to = timeline.assignMask(menuMaskClip, menuMaskEffect, menuMaskSlot, target)
        if (to.slot > 0)
            Ui.pickMask(menuMaskClip, to.effect, to.slot)
        return to
    }
    function deleteMask(clipId, index, slot) {
        if (!timeline.deleteMask(clipId, index, slot))
            return false
        if (Ui.maskClip === clipId && Ui.maskEffect === index && Ui.maskSlot === slot) {
            const left = timeline.masksOf(clipId, index)
            if (left.length > 0)
                Ui.maskSlot = left[0]
            else
                Ui.pickMask(0, -1)
        }
        return true
    }
    // A new mask on the effect (the mask buttons add one, as Premiere's).
    function addMask(clipId, index, shape) {
        const slot = timeline.addMask(clipId, program.position, shape, index)
        if (slot > 0)
            Ui.pickMask(clipId, index, slot)
        return slot
    }

    // Color Mode's rows in Premiere's groups. `fx` may be another block's
    // (an Adjustment shown under its last mask), so each row names its effect.
    function colorModeRows(fx) {
        const rows = []
        const byKey = {}
        for (const p of fx.params)
            byKey[p.key] = p
        const add = (key) => {
            const p = byKey[key]
            if (p)
                rows.push({ kind: key.endsWith("On") ? "check" : "param", param: p, label: p.label, fxIndex: fx.index, fxType: fx.type })
        }
        const balance = (suffix, label) => rows.push({ kind: "pair", label: label, params: [byKey["balanceX" + suffix], byKey["balanceY" + suffix]],
                                                       offset: [0, 0], fxIndex: fx.index, fxType: fx.type })
        rows.push({ kind: "heading", label: qsTr("Color And Contrast") })
        for (const k of ["lumOn", "contrast", "pivot", "exposure", "black", "chromaOn", "temperature", "tint", "saturation"])
            add(k)
        balance("", qsTr("Balance"))
        const ranges = [["S", qsTr("Shadows")], ["M", qsTr("Midtones")], ["H", qsTr("Highlights")]]
        for (const [suffix, name] of ranges) {
            rows.push({ kind: "heading", label: name })
            for (const k of ["contrast", "exposure", "temperature", "saturation"])
                add(k + suffix)
            balance(suffix, qsTr("%1 Balance").arg(name))
        }
        rows.push({ kind: "heading", label: qsTr("Color Shift") })
        add("shiftOn")
        add("shiftCount")
        const count = byKey.shiftCount ? Math.round(byKey.shiftCount.value) : 5
        for (let i = 1; i <= count; ++i)
            for (const k of ["shiftHue", "hueShift", "satShift", "lumShift"])
                add(k + i)
        rows.push({ kind: "heading", label: qsTr("Detail") })
        for (const k of ["detailOn", "texture", "sharpness"])
            add(k)
        return rows.filter(r => r.kind === "heading" || (r.param !== undefined ? !!r.param : r.params.every(x => !!x)))
    }
    // A Color panel mask: Path (with the tracker) and Transform for a shape,
    // the key's ranges for HSL and Luminance, then how it combines. The
    // last mask of an Adjustment carries the Adjustment's own rows.
    function colorMaskRows(fx, all) {
        const rows = []
        const byKey = {}
        for (const p of fx.params)
            byKey[p.key] = p
        const add = (key, kind) => { if (byKey[key]) rows.push({ kind: kind || "param", param: byKey[key], label: byKey[key].label }) }
        const kind = byKey.maskKind ? Math.round(byKey.maskKind.value) : 0
        if (kind === 0) {
            if (byKey.maskShape.value >= 1) {
                rows.push({ kind: "maskPath", param: byKey.maskShape, label: qsTr("Path") })
                rows.push({ kind: "heading", label: qsTr("Transform") })
                rows.push({ kind: "pair", label: qsTr("Center"), params: [byKey.maskX, byKey.maskY], offset: [0, 0] })
                rows.push({ kind: "pair", label: qsTr("Size"), params: [byKey.maskWidth, byKey.maskHeight], offset: [0, 0] })
                add("maskRotation")
            }
            add("maskFeather")
            add("maskOpacity")
            add("maskExpansion")
        } else {
            for (const k of kind === 1 ? ["hueCenter", "hueRange", "satMin", "satMax", "lumMin", "lumMax", "softness"] : ["lumMin", "lumMax", "softness"])
                add(k)
            add("maskOpacity")
        }
        add("maskInvert", "check")
        add("blend", "choice")
        const siblings = all.filter(e => e.type === "colorMask" && e.adjustment === fx.adjustment)
        const owner = all.find(e => e.index === fx.adjustment)
        if (owner && siblings.length > 0 && siblings[siblings.length - 1].index === fx.index)
            return rows.concat(colorModeRows(owner))
        return rows
    }

    function paramsByKey(fx) {
        const byKey = {}
        for (const p of fx.params || [])
            byKey[p.key] = p
        return byKey
    }
    // Particles shows its emitter's place and size only for an emitter
    // that has them, Burst Time with a burst, Rotation with shapes that
    // turn, and Tint Sprite (and the Sprite picture) with a sprite.
    function particleRowShown(key, byKey) {
        const value = (k) => byKey[k] ? byKey[k].value : 0
        const emitter = value("emitter"), shape = value("shape")
        if (key === "emitterX" || key === "emitterY" || key === "emitterAngle")
            return emitter > 0
        if (key === "emitterWidth")
            return emitter >= 2
        if (key === "emitterHeight")
            return emitter >= 3
        if (key === "burstTime" || key === "burstRepeat")
            return value("birthMode") >= 1
        if (key === "rotation" || key === "rotationSpeed" || key === "rotationRandom")
            return shape >= 1 && shape !== 5
        if (key === "spriteTint" || key === "sprite")
            return shape === 6
        return true
    }

    // The rows an effect shows. Motion groups Position and Anchor Point
    // into pairs and Uniform Scale into a checkbox, as Premiere does.
    // An effect object's rows, kept on it: a clip clicked back to hands out
    // the same effect objects (Ui.shareClip), and its rows were built again.
    // A Color panel Adjustment or mask reads the other effects: never kept.
    function rowsFor(fx, all) {
        if (fx.type === "colorMode" || fx.type === "colorMask")
            return rowsMade(fx, all)
        const size = timeline.frameWidth + "x" + timeline.frameHeight
        const held = fx.__rows
        if (held && held.size === size)
            return held.rows.slice()
        // An effect that only moved (a reorder, or an effect above it
        // removed) is a new object holding the same params and strings
        // arrays: its rows are the same, found on the params array.
        const moved = fx.params && fx.params.__rows
        if (moved && moved.size === size && moved.type === fx.type && moved.strings === fx.strings) {
            keepRows(fx, moved)
            return moved.rows.slice()
        }
        const rows = rowsMade(fx, all)
        const note = { size: size, type: fx.type, strings: fx.strings, rows: rows.slice() }
        keepRows(fx, note)
        if (fx.params && Object.isExtensible(fx.params))
            Object.defineProperty(fx.params, "__rows", { value: note, enumerable: false, writable: true, configurable: true })
        return rows
    }
    function keepRows(fx, note) {
        if (Object.isExtensible(fx))
            Object.defineProperty(fx, "__rows", { value: note, enumerable: false, writable: true, configurable: true })
    }
    function rowsMade(fx, all) {
        const rows = []
        const byKey = {}
        for (const p of fx.params)
            byKey[p.key] = p
        // A Color panel Adjustment with masks shows its values after its
        // masks, under the last one (colorMaskRows).
        if (fx.type === "colorMode")
            return (all || []).some(e => e.type === "colorMask" && e.adjustment === fx.index) ? [] : colorModeRows(fx)
        if (fx.type === "colorMask")
            return colorMaskRows(fx, all || [])
        if (fx.type === "motion") {
            rows.push({ kind: "pair", label: qsTr("Position"), params: [byKey.x, byKey.y], offset: [timeline.frameWidth / 2, timeline.frameHeight / 2] })
            rows.push({ kind: "param", param: byKey.scale, label: byKey.scale.label })
            rows.push({ kind: "param", param: byKey.scaleWidth, label: byKey.scaleWidth.label, disabled: byKey.uniform.value >= 0.5 })
            rows.push({ kind: "check", param: byKey.uniform, label: byKey.uniform.label })
            rows.push({ kind: "param", param: byKey.rotation, label: byKey.rotation.label })
            rows.push({ kind: "pair", label: qsTr("Anchor Point"), params: [byKey.anchorX, byKey.anchorY], offset: [0, 0] })
            if (byKey.antiFlicker)
                rows.push({ kind: "param", param: byKey.antiFlicker, label: byKey.antiFlicker.label })
            return rows
        }
        // The mask rows Opacity and Lumetri share: a group for each mask,
        // Mask (1), (2)... (their keys numbered as Ui.maskKey).
        const maskRows = () => {
            for (let k = 1; k <= Ui.maxMasks; ++k) {
                const at = (suffix) => byKey[Ui.maskKey(k, suffix)]
                const shape = at("Shape")
                if (!shape || shape.value < 1)
                    continue
                // Premiere's group: the mask's own heading, picked to show
                // and edit it in the Program Monitor, twirled shut to hide.
                const named = (fx.strings || []).find(s => s.key === Ui.maskKey(k, "Name"))
                rows.push({ kind: "maskHeader", param: shape, slot: k, invert: at("Invert"),
                            label: named && named.value ? named.value : qsTr("Mask (%1)").arg(k) })
                rows.push({ kind: "maskPath", param: shape, slot: k, label: qsTr("Mask Path") })
                rows.push({ kind: "pair", slot: k, label: qsTr("Mask Center"), params: [at("X"), at("Y")], offset: [0, 0] })
                rows.push({ kind: "pair", slot: k, label: qsTr("Mask Size"), params: [at("Width"), at("Height")], offset: [0, 0] })
                if (at("Rotation"))
                    rows.push({ kind: "param", slot: k, param: at("Rotation"), label: at("Rotation").label })
                rows.push({ kind: "param", slot: k, param: at("Feather"), label: at("Feather").label })
                if (at("Opacity"))
                    rows.push({ kind: "param", slot: k, param: at("Opacity"), label: at("Opacity").label })
                rows.push({ kind: "param", slot: k, param: at("Expansion"), label: at("Expansion").label })
                if (at("Roundness") && shape.value >= 2)
                    rows.push({ kind: "param", slot: k, param: at("Roundness"), label: at("Roundness").label })
                if (at("Blend"))
                    rows.push({ kind: "choice", slot: k, param: at("Blend"), label: at("Blend").label })
                rows.push({ kind: "check", slot: k, param: at("Invert"), label: at("Invert").label })
            }
        }
        if (fx.type === "opacity") {
            // As Premiere orders it: the mask tools, the mask, then
            // Opacity and Blend Mode.
            rows.push({ kind: "maskTools", param: byKey.maskShape, label: "" })
            maskRows()
            rows.push({ kind: "param", param: byKey.opacity, label: byKey.opacity.label })
            rows.push({ kind: "choice", param: byKey.blend, label: byKey.blend.label })
            return rows
        }
        if (fx.type === "lumetri") {
            if (byKey.maskShape) {
                rows.push({ kind: "maskTools", param: byKey.maskShape, label: "" })
                maskRows()
            }
            // Premiere's Lumetri sections; curves and looks are edited in
            // the Color Studio panel.
            const section = (label, keys) => {
                rows.push({ kind: "heading", label: label })
                for (const k of keys) {
                    const p = byKey[k]
                    if (p)
                        rows.push({ kind: !p.animatable && p.min === 0 && p.max === 1 ? "check" : "param", param: p, label: p.label })
                }
            }
            const wheels = (label, pairs) => {
                rows.push({ kind: "heading", label: label })
                for (const w of pairs)
                    if (byKey[w[1]]) {
                        rows.push({ kind: "pair", label: w[0], params: [byKey[w[1]], byKey[w[2]]], offset: [0, 0] })
                        rows.push({ kind: "param", param: byKey[w[3]], label: w[0] + " " + qsTr("Level") })
                    }
            }
            section(qsTr("Basic Correction"), ["temperature", "tint", "exposure", "contrast", "highlights", "shadows", "whites", "blacks", "saturation", "vibrance",
                                               "hdrWhite", "hdrSpecular", "hdrPeak"])
            section(qsTr("Creative"), ["lookIntensity", "fadedFilm", "creativeSharpen", "creativeVibrance", "creativeSaturation", "tintBalance"])
            rows.push({ kind: "pair", label: qsTr("Shadow Tint"), params: [byKey.shadowTintX, byKey.shadowTintY], offset: [0, 0] })
            rows.push({ kind: "pair", label: qsTr("Highlight Tint"), params: [byKey.highlightTintX, byKey.highlightTintY], offset: [0, 0] })
            wheels(qsTr("Color Wheels"), [[qsTr("Shadows"), "liftX", "liftY", "liftL"], [qsTr("Midtones"), "gammaX", "gammaY", "gammaL"],
                                          [qsTr("Highlights"), "gainX", "gainY", "gainL"]])
            section(qsTr("HSL Secondary"), ["hslOn", "hslHue", "hslRange", "hslSoftness", "hslSatMin", "hslLumMin", "hslLumMax",
                                            "hslHueShift", "hslSaturation", "hslLuminance"])
            section(qsTr("Vignette"), ["vignetteAmount", "vignetteMidpoint", "vignetteRoundness", "vignetteFeather"])
            return rows.filter(r => r.kind === "heading" || (r.param !== undefined ? !!r.param : r.params.every(x => !!x)))
        }
        // A shape shows Roundness only as a rectangle and Sides only as a polygon.
        const shapeKind = fx.type === "shape" ? ((fx.strings.find(s => s.key === "shape") || {}).value || "Rectangle") : ""
        // Effects with a mask of their own: the mask tools first, as on
        // Opacity, and the mask's rows after the effect's own.
        if (byKey.maskShape)
            rows.push({ kind: "maskTools", param: byKey.maskShape, label: "" })
        const maskKey = /^mask\d?(Shape|X|Y|Width|Height|Rotation|Feather|Opacity|Expansion|Invert|Roundness|Blend)$/
        // A plain loop, the regex only for keys starting "mask": this runs
        // for every keyframed effect on each playhead step.
        let list = fx.params
        if (byKey.maskShape) {
            list = []
            for (const p of fx.params)
                if (!p.key.startsWith("mask") || !maskKey.test(p.key))
                    list.push(p)
        }
        // Dynamics Processing with a drawn curve: Threshold, Ratio and Knee
        // no longer shape it, so they show dimmed.
        const curveDrawn = fx.type === "compressor" && ((fx.strings || []).find(s => s.key === "curve") || {}).value > ""
        for (let i = 0; i < list.length; ++i) {
            const p = list[i]
            if ((p.key === "corner" && shapeKind !== "" && shapeKind !== "Rectangle")
                || (p.key === "sides" && shapeKind !== "" && shapeKind !== "Polygon" && shapeKind !== "Star")
                || (p.key === "starInner" && shapeKind !== "" && shapeKind !== "Star"))
                continue
            // Puppet shows only the pins in use, each as its Position;
            // where a pin was put stays out of sight.
            if (fx.type === "puppet") {
                const pin = /^pin(\d+)(X|Y|RestX|RestY|On)$/.exec(p.key)
                const on = pin ? byKey["pin" + pin[1] + "On"] : null
                if (pin && (pin[2] !== "X" || !on || on.value < 0.5))
                    continue
            }
            if (fx.type === "particles" && !particleRowShown(p.key, byKey))
                continue
            // A point on the picture ("Center X", "Center Y") shows as one
            // row with two numbers, as Premiere does.
            const next = list[i + 1]
            if (next && p.label.endsWith(" X") && next.label.endsWith(" Y")
                    && p.label.slice(0, -2) === next.label.slice(0, -2) && p.choices.length === 0 && next.choices.length === 0) {
                rows.push({ kind: "pair", label: p.label.slice(0, -2), params: [p, next], offset: [0, 0] })
                ++i
                continue
            }
            if (p.choices.length > 0)
                rows.push({ kind: "choice", param: p, label: p.label })
            // Bypass is a switch even where I can keyframe it (Volume).
            else if ((!p.animatable || p.key === "bypass") && p.min === 0 && p.max === 1)
                rows.push({ kind: "check", param: p, label: p.label })
            else
                rows.push({ kind: "param", param: p, label: p.label, disabled: curveDrawn && ["threshold", "ratio", "knee"].includes(p.key) })
        }
        if (byKey.maskShape)
            maskRows()
        return rows
    }

    // A picked transition: its preview, duration, alignment, curve and
    // settings, as Premiere shows them (TransitionControls.qml).
    TransitionControls {
        id: transitionPanel
        anchors.fill: parent
        z: 10
        pick: controls.transitionPick
        leftWidth: controls.leftWidth
        laneWidth: controls.lanesShown ? controls.laneWidth + 14 : 0
    }

    Text {
        visible: !controls.videoId && !controls.audioId
        anchors.centerIn: parent
        text: qsTr("(no clips selected)")
        color: Style.textDim
        font.pixelSize: Style.body
    }

    ColumnLayout {
        visible: controls.videoId || controls.audioId
        anchors.fill: parent
        spacing: 0

        // Header: clip name on the left, the clip's span and playhead on the lane.
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 34
            color: Style.panelAlt
            // Premiere's two chips: the master clip (opens it in the Source
            // Monitor) and the clip in the sequence, whose effects show here.
            Row {
                x: 6
                anchors.verticalCenter: parent.verticalCenter
                spacing: 6
                component Chip: Rectangle {
                    id: chip
                    property string icon
                    property string label
                    property bool current: false
                    signal clicked()
                    signal doubleClicked()
                    TextMetrics { id: chipMetrics; font.family: Style.font; font.pixelSize: Style.body; text: chip.label }
                    width: Math.min(chipMetrics.advanceWidth + 15 + 6 + 20, (controls.leftWidth - 24) / 2)
                    height: 26
                    radius: 6
                    color: current ? (chipMouse.containsMouse ? Style.strong : Style.gray(0.84)) : chipMouse.containsMouse ? Style.hover : Style.gray(0.115)
                    border.width: current ? 0 : 1
                    border.color: Style.gray(0.38)
                    readonly property color ink: current ? Style.onStrong : Style.text
                    Row {
                        id: chipRow
                        x: 9
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 6
                        Icon { hostWindow: controls.hostWindow; id: chipIcon; anchors.verticalCenter: parent.verticalCenter; name: chip.icon; size: 15; color: chip.ink }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            width: chip.width - 18 - chipIcon.width - 6
                            text: chip.label
                            color: chip.ink
                            font.family: Style.font
                            font.pixelSize: Style.body
                            elide: Text.ElideRight
                        }
                    }
                    MouseArea { id: chipMouse; anchors.fill: parent; hoverEnabled: true; onClicked: chip.clicked(); onDoubleClicked: chip.doubleClicked() }
                }
                Chip {
                    objectName: "ecSourceChip"
                    icon: "film"
                    current: controls.masterMode
                    label: qsTr("Master · %1").arg(controls.clipName)
                    onClicked: if (controls.masterPath) controls.masterMode = true
                    onDoubleClicked: Ui.run("clip.openInSource")
                    PTip { visible: parent.hovered; text: qsTr("The master clip's effects, on every clip of this media (double-click opens it in the Source Monitor)") }
                    readonly property bool hovered: chipHover.hovered
                    HoverHandler { id: chipHover }
                }
                Chip {
                    objectName: "ecSequenceChip"
                    current: !controls.masterMode
                    onClicked: controls.masterMode = false
                    icon: "insertNest"
                    label: ((timeline.openSequences.find(s => s.id === timeline.activeSequence) || {}).name || qsTr("Sequence")) + " · " + controls.clipName
                }
            }
            // Premiere's time ruler over the lanes: timecodes and ticks for
            // the part of the clip shown, and the playhead's blue tab.
            Item {
                id: laneHeader
                objectName: "ecRuler"
                x: controls.leftWidth
                width: controls.laneWidth
                height: parent.height
                clip: true
                readonly property real ppf: controls.lanePxPerFrame
                readonly property int nominal: Math.max(1, Math.round(timeline.fps))
                // The tick spacing: the smallest step whose labels stay apart.
                readonly property real major: {
                    const units = [1, 2, 5, 10].filter(u => u < nominal)
                    for (const sec of [1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600])
                        units.push(sec * nominal)
                    for (const u of units)
                        if (u * ppf >= 86)
                            return u
                    return units[units.length - 1]
                }
                readonly property int parts: major === 1 ? 1 : major === 2 ? 2 : (major % 5 === 0 ? 5 : 4)
                readonly property real minor: major / parts
                readonly property real firstTick: Math.floor(controls.viewFirst / major) * major
                readonly property int tickCount: Math.min(400, Math.ceil(width / Math.max(1, minor * ppf)) + parts + 1)
                // Ticks and labels in counts rounded up to 16, the spares
                // hidden: resizing the panel or zooming no longer builds and
                // drops ticks (and a label for every minor tick) each step.
                Repeater {
                    model: Math.ceil(laneHeader.tickCount / 16) * 16
                    Rectangle {
                        required property int index
                        readonly property real frame: laneHeader.firstTick + index * laneHeader.minor
                        readonly property bool isMajor: index % laneHeader.parts === 0
                        visible: index < laneHeader.tickCount
                        x: Math.round(controls.laneX(frame))
                        anchors.bottom: parent.bottom
                        width: 1
                        height: isMajor ? 9 : 4
                        color: Style.gray(0.42)
                    }
                }
                Repeater {
                    model: Math.ceil(laneHeader.tickCount / laneHeader.parts / 8) * 8
                    Text {
                        required property int index
                        readonly property real frame: laneHeader.firstTick + index * laneHeader.major
                        visible: index * laneHeader.parts < laneHeader.tickCount
                        x: Math.round(controls.laneX(frame)) + 3
                        y: laneHeader.height - 13 - 9
                        text: visible ? (controls.audioUnits ? controls.timeText(frame) : timeline.timecode(Math.round(frame))) : ""
                        color: Style.textDim
                        font.family: Style.font
                        font.pixelSize: Math.max(8, Style.small - 1)
                        font.features: { "tnum": 1 }
                    }
                }
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
                Item {
                    objectName: "ecPlayhead"
                    visible: program.position >= controls.viewFirst && program.position <= controls.viewFirst + controls.viewFrames
                    x: controls.laneX(program.position)
                    height: parent.height
                    z: 3
                    Rectangle { x: -6; y: 2; width: 12; height: 8; radius: 2; color: Style.playhead }
                    Rectangle { x: -3.5; y: 6.5; width: 7; height: 7; rotation: 45; color: Style.playhead }
                    Rectangle { x: 0; y: 9; width: 1; height: parent.height - 9; color: Style.playhead }
                }
                // Sequence markers over the clip, as in Premiere's Effect
                // Controls time ruler.
                Repeater {
                    model: controls.laneMarkers
                    Item {
                        required property var modelData
                        objectName: "ecMarker"
                        x: controls.laneX(modelData.frame) - 4
                        y: 1
                        width: Math.max(8, modelData.duration * controls.lanePxPerFrame + 8)
                        height: 8
                        z: 2
                        Rectangle { width: Math.max(0, parent.width - 8); x: 4; y: 2; height: 4; visible: modelData.duration > 0; color: Qt.alpha(Style.markerColor(modelData.color), 0.6) }
                        Rectangle { width: 7; height: 7; rotation: 45; color: Style.markerColor(modelData.color); border.color: Style.markerRim }
                        PTip { visible: markerHover.containsMouse && text !== ""; text: modelData.name || modelData.comment || "" }
                        MouseArea { id: markerHover; anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.NoButton }
                    }
                }
                // The clip's markers: a line down the lanes from a notch on
                // the ruler, so keys can be lined up with them (and snap there).
                Repeater {
                    model: controls.laneClipMarkers
                    Item {
                        required property var modelData
                        objectName: "ecClipMarker"
                        x: controls.laneX(modelData.at) - 4
                        y: 1
                        width: 8
                        height: 10
                        z: 2
                        Rectangle { x: 0; y: 0; width: 8; height: 6; color: Style.markerColor(0); border.color: Style.markerRim }
                        Rectangle { x: 3.5; y: 6; width: 1; height: 4; color: Style.markerColor(0) }
                        PTip { visible: clipMarkerHover.containsMouse; text: modelData.name || qsTr("Clip marker") }
                        MouseArea { id: clipMarkerHover; anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.NoButton }
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    preventStealing: true
                    onPressed: (event) => program.seek(controls.frameAtLane(event.x))
                    onPositionChanged: (event) => program.seek(controls.frameAtLane(event.x))
                }
                LaneZoom { anchors.fill: parent; z: 4 }
            }
        }

        Flickable {
            id: propertyFlick
            WheelScroller {}
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            // Drags draw marquees; the wheel and trackpad scroll.
            interactive: false
            MarqueeArea {
                x: controls.leftWidth
                width: controls.laneWidth
                height: Math.max(column.implicitHeight, propertyFlick.height)
                z: -1
            }
            LaneZoom {
                objectName: "ecLaneZoom"
                visible: controls.lanesShown
                x: controls.leftWidth
                width: controls.laneWidth
                height: Math.max(column.implicitHeight, propertyFlick.height)
                z: 20
            }
            // The playhead through every lane, unbroken between effects.
            Rectangle {
                objectName: "ecLanePlayhead"
                visible: controls.lanesShown && program.position >= controls.viewFirst && program.position <= controls.viewFirst + controls.viewFrames
                x: Math.round(controls.leftWidth + controls.laneX(program.position))
                y: propertyFlick.contentY
                width: 1
                height: propertyFlick.height
                color: Style.playhead
                z: 5
            }
            contentHeight: column.implicitHeight
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}

            Column {
                id: column
                width: parent.width

                // Master clip effects: plain values, no keyframes.
                Column {
                    objectName: "masterEffects"
                    visible: controls.masterMode
                    width: parent.width
                    spacing: 2
                    Text {
                        x: 8
                        width: parent.width - 16
                        visible: controls.masterList.length === 0
                        topPadding: 8
                        wrapMode: Text.Wrap
                        text: qsTr("No master clip effects. Effects added here apply to every clip of %1, in every sequence, ahead of each clip's own.").arg(controls.clipName)
                        color: Style.textFaint
                        font.pixelSize: Style.small
                    }
                    // Keyed by count (and rows below by theirs): masterList is
                    // a fresh array after every edit, each drag step too.
                    Repeater {
                        model: controls.masterList.length
                        Column {
                            id: masterBlock
                            required property int index
                            readonly property var modelData: controls.masterList[index] || ({ index: -1, name: "", params: [] })
                            width: column.width
                            Rectangle {
                                width: parent.width
                                height: 26
                                color: Style.panelAlt
                                Row {
                                    x: 6
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: 8
                                    PCheckBox {
                                        objectName: "masterEnabled_" + masterBlock.modelData.index
                                        anchors.verticalCenter: parent.verticalCenter
                                        checked: masterBlock.modelData.enabled
                                        onToggled: timeline.setMasterEffectEnabled(controls.masterPath, masterBlock.modelData.index, checked)
                                    }
                                    Text { anchors.verticalCenter: parent.verticalCenter; text: masterBlock.modelData.name; color: Style.text; font.pixelSize: Style.body; font.weight: Font.DemiBold }
                                }
                                IconButton { hostWindow: controls.hostWindow;
                                    objectName: "masterRemove_" + masterBlock.modelData.index
                                    anchors.right: parent.right
                                    anchors.rightMargin: 6
                                    anchors.verticalCenter: parent.verticalCenter
                                    icon: "trash"
                                    iconSize: 12
                                    tip: qsTr("Remove from the master clip")
                                    onClicked: timeline.removeMasterEffect(controls.masterPath, masterBlock.modelData.index)
                                }
                            }
                            Repeater {
                                model: (masterBlock.modelData.params || []).length
                                RowLayout {
                                    id: masterParam
                                    required property int index
                                    readonly property var modelData: (masterBlock.modelData.params || [])[index] || ({ key: "", label: "", value: 0, min: 0, max: 1, step: 1 })
                                    width: column.width
                                    height: 24
                                    spacing: 8
                                    readonly property bool isChoice: (modelData.choices || []).length > 0
                                    readonly property bool isSwitch: !isChoice && modelData.min === 0 && modelData.max === 1 && modelData.step === 1
                                    Item { Layout.preferredWidth: 38; height: 1 }
                                    Text { Layout.preferredWidth: 130; text: masterParam.modelData.label; color: Style.text; font.pixelSize: Style.body; elide: Text.ElideRight }
                                    HotNumber {
                                        objectName: "masterParam_" + masterBlock.modelData.index + "_" + masterParam.modelData.key
                                        visible: !masterParam.isChoice && !masterParam.isSwitch
                                        value: masterParam.modelData.value
                                        from: masterParam.modelData.min; to: masterParam.modelData.max
                                        step: masterParam.modelData.step; decimals: masterParam.modelData.decimals
                                        suffix: masterParam.modelData.suffix
                                        onEdited: (v) => timeline.setMasterParam(controls.masterPath, masterBlock.modelData.index, masterParam.modelData.key, v)
                                    }
                                    PComboBox {
                                        visible: masterParam.isChoice
                                        Layout.preferredWidth: 160
                                        model: masterParam.modelData.choices || []
                                        currentIndex: Math.round(masterParam.modelData.value)
                                        onActivated: (i) => timeline.setMasterParam(controls.masterPath, masterBlock.modelData.index, masterParam.modelData.key, i)
                                    }
                                    PCheckBox {
                                        visible: masterParam.isSwitch
                                        checked: masterParam.modelData.value >= 0.5
                                        onToggled: timeline.setMasterParam(controls.masterPath, masterBlock.modelData.index, masterParam.modelData.key, checked ? 1 : 0)
                                    }
                                    Item { Layout.fillWidth: true }
                                }
                            }
                        }
                    }
                    // Add Effect: the video or audio ones, by name.
                    RowLayout {
                        width: column.width
                        height: 34
                        spacing: 8
                        Item { Layout.preferredWidth: 2; height: 1 }
                        PComboBox {
                            id: masterAdd
                            objectName: "masterAdd"
                            Layout.preferredWidth: 240
                            boxed: true
                            readonly property var choices: controls.masterMode
                                ? timeline.effectList().filter(e => !e.transition && e.video === controls.clipIsVideo).sort((a, b) => a.name.localeCompare(b.name))
                                : []
                            model: [qsTr("Add Effect…")].concat(choices.map(e => e.name))
                            onActivated: (i) => {
                                if (i > 0)
                                    timeline.addMasterEffect(controls.masterPath, choices[i - 1].type)
                                currentIndex = 0
                            }
                        }
                    }
                    // Or drop one from the Effects panel.
                    DropArea {
                        width: column.width
                        height: 60
                        keys: ["a1edit/effect"]
                        onDropped: (drop) => {
                            const effect = Ui.dragMedia
                            if (effect && !effect.transition && !effect.look && !effect.preset && !effect.process)
                                timeline.addMasterEffect(controls.masterPath, effect.type)
                            drop.accept()
                        }
                        Text { anchors.centerIn: parent; text: qsTr("Drop an effect here"); color: Style.textFaint; font.pixelSize: Style.small }
                    }
                }

                SectionHeader { visible: controls.videoId !== 0 && !controls.masterMode; text: qsTr("Video"); clipData: controls.videoId ? controls.videoClip : null }
                Repeater {
                    id: videoBlocks
                    model: videoFxModel
                    EffectSlot {}
                }
                SectionHeader { visible: controls.audioId !== 0 && !controls.masterMode; text: qsTr("Audio"); audio: true; clipData: controls.videoId ? null : controls.audioClip }
                Repeater {
                    id: audioBlocks
                    model: audioFxModel
                    EffectSlot {}
                }
                Item { width: 1; height: 24 }
            }
        }

        // Premiere's zoom bar under the lanes: drag its round ends to zoom
        // in on part of the clip, the bar between them to pan, double-click
        // to see the whole clip again.
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: 18
            visible: controls.lanesShown
            Rectangle { anchors.fill: parent; color: Style.panel }
            Item {
                id: ecZoomBar
                objectName: "ecZoomBar"
                x: controls.leftWidth + 2
                width: controls.laneWidth - 4
                anchors.verticalCenter: parent.verticalCenter
                height: 14
                readonly property real knob: 13
                readonly property real room: Math.max(1, width - knob)
                readonly property real least: controls.leastSpan
                Rectangle { anchors.verticalCenter: parent.verticalCenter; width: parent.width; height: 8; radius: 4; color: Style.gray(0.17) }
                Rectangle {
                    id: ecThumb
                    x: controls.viewStart * ecZoomBar.room
                    width: controls.viewSpan * ecZoomBar.room + ecZoomBar.knob
                    anchors.verticalCenter: parent.verticalCenter
                    height: 12
                    radius: 6
                    color: ecThumbMouse.containsMouse || ecThumbMouse.pressed ? Style.gray(0.50) : Style.gray(0.42)
                    MouseArea {
                        id: ecThumbMouse
                        anchors { fill: parent; leftMargin: ecZoomBar.knob; rightMargin: ecZoomBar.knob }
                        hoverEnabled: true
                        preventStealing: true
                        property real pressX
                        property real startFrom
                        onPressed: (event) => { pressX = mapToItem(ecZoomBar, event.x, 0).x; startFrom = controls.viewStart }
                        onPositionChanged: (event) => {
                            if (!pressed)
                                return
                            const span = controls.viewSpan
                            const start = Math.max(0, Math.min(1 - span, startFrom + (mapToItem(ecZoomBar, event.x, 0).x - pressX) / ecZoomBar.room))
                            controls.viewStart = start
                            controls.viewEnd = start + span
                        }
                        onDoubleClicked: controls.resetView()
                    }
                }
                Repeater {
                    model: 2
                    Rectangle {
                        id: ecKnob
                        required property int index
                        objectName: index === 0 ? "ecZoomStart" : "ecZoomEnd"
                        readonly property bool first: index === 0
                        x: first ? ecThumb.x : ecThumb.x + ecThumb.width - ecZoomBar.knob
                        anchors.verticalCenter: parent.verticalCenter
                        width: ecZoomBar.knob
                        height: ecZoomBar.knob
                        radius: width / 2
                        color: Style.gray(0.13)
                        border.width: 2
                        border.color: ecKnobMouse.containsMouse || ecKnobMouse.pressed ? Style.strong : Style.text
                        MouseArea {
                            id: ecKnobMouse
                            anchors { fill: parent; margins: -3 }
                            hoverEnabled: true
                            preventStealing: true
                            cursorShape: Qt.SizeHorCursor
                            onPositionChanged: (event) => {
                                if (!pressed)
                                    return
                                const f = Math.max(0, Math.min(1, (mapToItem(ecZoomBar, event.x, 0).x - ecZoomBar.knob / 2) / ecZoomBar.room))
                                if (ecKnob.first)
                                    controls.viewStart = Math.min(f, controls.viewEnd - ecZoomBar.least)
                                else
                                    controls.viewEnd = Math.max(f, controls.viewStart + ecZoomBar.least)
                            }
                            onDoubleClicked: controls.resetView()
                        }
                    }
                }
            }
        }

        // Footer: the current time on the left; Filter Properties, Pin to
        // Clip, the timeline view, audio playback and Snap on the right.
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 26
            color: Style.panelAlt
            Rectangle { width: parent.width; height: 1; color: Style.border }
            Text {
                objectName: "ecTime"
                x: 10
                anchors.verticalCenter: parent.verticalCenter
                text: controls.timeText(program.position)
                color: Style.accentInk
                font.family: Style.font
                font.pixelSize: Style.body + 1
                font.features: { "tnum": 1 }
            }
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 8
                anchors.verticalCenter: parent.verticalCenter
                spacing: 4
                // Search the clip's effects and properties by name; Escape clears it.
                PTextField {
                    id: searchField
                    objectName: "ecSearch"
                    anchors.verticalCenter: parent.verticalCenter
                    width: Math.max(90, Math.min(190, controls.leftWidth - 200))
                    height: 22
                    placeholderText: qsTr("Search properties")
                    text: controls.search
                    onTextEdited: controls.search = text
                    onEscaped: { controls.search = ""; text = "" }
                }
                IconButton { hostWindow: controls.hostWindow;
                    visible: controls.search !== ""
                    icon: "close"
                    iconSize: 11
                    tip: qsTr("Clear the search")
                    onClicked: controls.search = ""
                }
                IconButton { hostWindow: controls.hostWindow;
                    objectName: "ecFilter"
                    icon: "funnel"
                    iconSize: 13
                    checked: controls.onlyKeyframed
                    tip: qsTr("Filter Properties: show only keyframed properties")
                    onClicked: controls.onlyKeyframed = !controls.onlyKeyframed
                }
                IconButton { hostWindow: controls.hostWindow;
                    icon: "lock"
                    iconSize: 12
                    checked: controls.pinned
                    tip: qsTr("Pin to Clip")
                    onClicked: controls.pinned = !controls.pinned
                }
                IconButton { hostWindow: controls.hostWindow;
                    icon: "list"
                    iconSize: 12
                    checked: controls.timelineView
                    tip: qsTr("Show/Hide Timeline View")
                    onClicked: controls.timelineView = !controls.timelineView
                }
                // Play only this clip's audio, and loop it (Ctrl+L here).
                IconButton { hostWindow: controls.hostWindow;
                    objectName: "ecPlayAudio"
                    visible: prefs.ecAudioPlayback !== false
                    icon: "speaker"
                    iconSize: 12
                    enabled: controls.audioId > 0
                    // position: auditioning() doesn't notify; a switch to another clip shows within a frame.
                    checked: program.playing && (program.position, program.auditioning()) === controls.audioId && controls.audioId > 0
                    tip: qsTr("Play Only the Audio for This Clip")
                    onClicked: controls.playAudio()
                }
                IconButton { hostWindow: controls.hostWindow;
                    visible: prefs.ecAudioPlayback !== false
                    icon: "loop"
                    iconSize: 12
                    checked: prefs.ecLoopAudio === true
                    tip: qsTr("Toggle Looping Audio Playback")
                    onClicked: prefs.set("ecLoopAudio", !prefs.ecLoopAudio)
                }
                IconButton { hostWindow: controls.hostWindow;
                    icon: "magnet"
                    iconSize: 12
                    checked: controls.snapKeys
                    tip: qsTr("Snap keyframes to the playhead")
                    onClicked: controls.snapKeys = !controls.snapKeys
                }
            }
        }
    }

    // The line between the properties and the keyframe lanes: drag it to
    // give either more room, as Premiere's. Double-click puts it back.
    MouseArea {
        id: splitter
        objectName: "ecSplitter"
        visible: controls.lanesShown && (controls.videoId || controls.audioId)
        x: controls.leftWidth - 3
        y: 34
        width: 7
        height: Math.max(0, parent.height - y - 30)
        z: 15
        hoverEnabled: true
        cursorShape: Qt.SplitHCursor
        preventStealing: true
        property real grabbedAt: 0
        onPressed: (event) => grabbedAt = event.x
        onPositionChanged: (event) => {
            if (!pressed || controls.width <= 0)
                return
            const left = controls.leftWidth + event.x - grabbedAt
            controls.split = Math.max(0.2, Math.min(0.9, left / controls.width))
        }
        onReleased: prefs.set("ecSplit", controls.split)
        onDoubleClicked: { controls.split = 0.6; prefs.set("ecSplit", 0.6) }
        Rectangle {
            x: 3
            width: 1
            height: parent.height
            color: Style.accent
            visible: splitter.containsMouse || splitter.pressed
        }
    }

    Rectangle {
        visible: controls.keyMarquee.width > 0 || controls.keyMarquee.height > 0
        x: controls.keyMarquee.x
        y: controls.keyMarquee.y
        width: controls.keyMarquee.width
        height: controls.keyMarquee.height
        color: Qt.alpha(Style.accent, 0.12)
        border.color: Style.accent
        z: 20
    }
    Rectangle {
        visible: controls.keyHint !== ""
        x: controls.keyHintAt.x
        y: controls.keyHintAt.y
        width: keyHintText.implicitWidth + 14
        height: keyHintText.implicitHeight + 8
        radius: Math.min(4, theme.radius)
        color: Style.hintBack
        border.color: Style.hintBorder
        z: 21
        Text {
            id: keyHintText
            anchors.centerIn: parent
            text: controls.keyHint
            color: "white"
            font.pixelSize: Style.small
            font.features: { "tnum": 1 }
        }
    }

    // The keyframe marquee: on an empty lane, a header row or the space
    // below, a click drops the keyframe selection and a drag picks every
    // keyframe it covers, across rows; Shift or Ctrl adds to the selection.
    component MarqueeArea: MouseArea {
        preventStealing: true
        property point start
        property bool additive
        onPressed: (event) => {
            Ui.activePanel = "effectControls"
            additive = (event.modifiers & (Qt.ShiftModifier | Qt.ControlModifier)) !== 0
            if (!additive)
                Ui.selectedKeys = []
            start = mapToItem(controls, event.x, event.y)
            controls.keyMarquee = Qt.rect(start.x, start.y, 0, 0)
        }
        onPositionChanged: (event) => {
            const p = mapToItem(controls, event.x, event.y)
            controls.keyMarquee = Qt.rect(Math.min(start.x, p.x), Math.min(start.y, p.y), Math.abs(p.x - start.x), Math.abs(p.y - start.y))
        }
        onReleased: {
            // A copy: a rect read from a property is a live reference in
            // Qt 6, and would read back as the cleared marquee below.
            const m = controls.keyMarquee
            const area = Qt.rect(m.x, m.y, m.width, m.height)
            controls.keyMarquee = Qt.rect(0, 0, 0, 0)
            if (area.width < 3 && area.height < 3)
                return
            controls.marqueePicks = []
            controls.keyMarqueeCommitted(area)
            const picks = controls.marqueePicks
            controls.marqueePicks = []
            const seen = additive ? Ui.selectedKeys : []
            if (seen.length === 0) {
                Ui.selectedKeys = picks
            } else {
                // O(N + M log N) indexed deduplication preserving < 0.5 frame tolerance (#126).
                const byLane = new Map()
                for (const k of seen) {
                    const id = k.clipId + ":" + k.index + ":" + k.key
                    let arr = byLane.get(id)
                    if (!arr) { arr = []; byLane.set(id, arr) }
                    arr.push(k.frame)
                }
                for (const arr of byLane.values())
                    arr.sort((a, b) => a - b)
                const hasNear = (arr, f) => {
                    let lo = 0, hi = arr.length
                    while (lo < hi) {
                        const mid = (lo + hi) >> 1
                        if (arr[mid] < f) lo = mid + 1; else hi = mid
                    }
                    return (lo < arr.length && Math.abs(arr[lo] - f) < 0.5)
                        || (lo > 0 && Math.abs(arr[lo - 1] - f) < 0.5)
                }
                const added = []
                for (const e of picks) {
                    const arr = byLane.get(e.clipId + ":" + e.index + ":" + e.key)
                    if (!arr || !hasNear(arr, e.frame))
                        added.push(e)
                }
                Ui.selectedKeys = seen.concat(added)
            }
        }
        onCanceled: controls.keyMarquee = Qt.rect(0, 0, 0, 0)
    }

    // A keyframed color's lane: its keys (stored on three hidden channels,
    // <key>@r, @g and @b) drawn as a number's are, and picked, dragged,
    // marqueed, deleted, copied and given an interpolation through the same
    // selection, each key standing for its three channels.
    component ColorKeyLane: Item {
        id: colorLane
        property int clipId
        property int effectIndex
        property string effectType
        property var entry: ({})
        readonly property var keys: entry && entry.keys ? entry.keys : []
        readonly property var channels: entry && entry.key ? [entry.key + "@r", entry.key + "@g", entry.key + "@b"] : []
        function entriesAt(frame, interpolation) {
            return channels.map(key => ({ clipId: clipId, index: effectIndex, type: effectType, key: key, frame: frame,
                                          interpolation: interpolation }))
        }
        clip: true
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.gray(0.1) }
        MarqueeArea { anchors.fill: parent }
        Repeater {
            model: colorLane.keys.length
            Item {
                id: colorKey
                objectName: "ecColorKey"
                required property int index
                readonly property real frame: colorLane.keys[index] !== undefined ? colorLane.keys[index] : 0
                readonly property int interpolation: colorLane.entry.keyInterpolations ? (colorLane.entry.keyInterpolations[index] || 0) : 0
                readonly property bool picked: { Ui.selectedKeys; return colorLane.channels.length > 0 && Ui.isKeySelected(colorLane.clipId, colorLane.effectIndex, colorLane.channels[0], frame) }
                readonly property real shownFrame: frame + (picked && controls.keyDragging ? controls.keyDrag : 0)
                x: controls.laneX(shownFrame) - width / 2
                width: 18
                height: colorLane.height
                z: picked ? 2 : 1
                Connections {
                    target: controls
                    function onKeyMarqueeCommitted(area) {
                        const c = colorKey.mapToItem(controls, colorKey.width / 2, colorKey.height / 2)
                        if (c.x >= area.x && c.x <= area.x + area.width && c.y >= area.y && c.y <= area.y + area.height)
                            controls.marqueePicks = controls.marqueePicks.concat(colorLane.entriesAt(colorKey.frame, colorKey.interpolation))
                    }
                }
                readonly property string shape: ["kfLinear", "kfHold", "kfBezier", "kfBezier", "kfBezier", "kfAuto", "kfBezier"][interpolation] || "kfLinear"
                Icon { hostWindow: controls.hostWindow;
                    anchors.centerIn: parent
                    name: colorKey.shape + "Edge"
                    size: colorKeyMouse.containsMouse || colorKeyMouse.pressed ? 20 : 19
                    color: Style.keyEdge
                }
                Icon { hostWindow: controls.hostWindow;
                    anchors.centerIn: parent
                    name: colorKey.shape
                    size: colorKeyMouse.containsMouse || colorKeyMouse.pressed ? 20 : 19
                    color: colorKey.picked ? Style.accent : colorKeyMouse.containsMouse ? Style.keyHover : Style.gray(0.86)
                }
                MouseArea {
                    id: colorKeyMouse
                    anchors.fill: parent
                    anchors.topMargin: -2
                    anchors.bottomMargin: -2
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    preventStealing: true
                    hoverEnabled: true
                    cursorShape: pressed ? Qt.SizeHorCursor : Qt.PointingHandCursor
                    property real pressFrame
                    onPressed: (event) => {
                        pressFrame = controls.frameAtLane(mapToItem(colorLane, event.x, 0).x)
                        Ui.activePanel = "effectControls"
                        const mine = colorLane.entriesAt(colorKey.frame, colorKey.interpolation)
                        if (event.modifiers & Qt.ShiftModifier)
                            Ui.selectedKeys = colorKey.picked
                                ? Ui.selectedKeys.filter(k => !mine.some(e => e.clipId === k.clipId && e.index === k.index && e.key === k.key && Math.abs(e.frame - k.frame) < 0.5))
                                : Ui.selectedKeys.concat(mine)
                        else if (!colorKey.picked)
                            Ui.selectedKeys = mine
                        if (event.button === Qt.RightButton)
                            colorKeyMenu.createObject(colorLane, { frame: colorKey.frame }).popup()
                    }
                    onPositionChanged: (event) => {
                        if (!pressed || (pressedButtons & Qt.RightButton) || !colorKey.picked)
                            return
                        const at = controls.frameAtLane(mapToItem(colorLane, event.x, 0).x)
                        if (!controls.keyDragging && Math.abs(at - pressFrame) < 1)
                            return
                        const landed = controls.snapKeyFrame(colorKey.frame + at - pressFrame, (event.modifiers & Qt.ShiftModifier) !== 0)
                        controls.keyDrag = landed - colorKey.frame
                        controls.keyDragging = true
                        controls.showKeyHint(timeline.timecode(Math.round(landed)), colorKey, colorKey.width / 2)
                    }
                    onReleased: controls.finishKeyDrag()
                    onCanceled: { controls.keyDrag = 0; controls.keyDragging = false; controls.keyHint = "" }
                    onDoubleClicked: program.seek(Math.round(colorKey.frame))
                }
            }
        }
        Component {
            id: colorKeyMenu
            PMenu {
                id: keyMenuPopup
                onClosed: destroy()
                property real frame
                readonly property var targets: Ui.selectedKeys.length > 0 ? Ui.selectedKeys : colorLane.entriesAt(frame, 0)
                // Every picked key (three channels each) as one undo step.
                function set(kind) {
                    timeline.beginGesture()
                    for (const k of targets)
                        timeline.setKeyInterpolation(k.clipId, k.index, k.key, k.frame, kind)
                    timeline.endGesture()
                }
                PMenuItem { text: qsTr("Go to Keyframe"); onTriggered: program.seek(Math.round(keyMenuPopup.frame)) }
                PMenuSeparator {}
                PMenuItem { text: qsTr("Copy"); shortcut: keymap.shortcutText("edit.copy"); onTriggered: { Ui.activePanel = "effectControls"; Ui.run("edit.copy") } }
                PMenuItem { text: qsTr("Clear"); shortcut: keymap.shortcutText("edit.clear"); onTriggered: { Ui.activePanel = "effectControls"; Ui.run("edit.clear") } }
                PMenuSeparator {}
                PMenuItem { text: qsTr("Linear"); onTriggered: keyMenuPopup.set(0) }
                PMenuItem { text: qsTr("Hold"); onTriggered: keyMenuPopup.set(1) }
                PMenuItem { text: qsTr("Ease In"); onTriggered: keyMenuPopup.set(3) }
                PMenuItem { text: qsTr("Ease Out"); onTriggered: keyMenuPopup.set(4) }
            }
        }
    }

    // The keyframe navigator's buttons: a bare glyph, as in Premiere.
    // A Repeater's model of `size` rows that grows and shrinks at its end:
    // given a plain count, a change of one remade every delegate (a key
    // move that split or joined a frame remade the whole lane's dots).
    component CountModel: ListModel {
        property int size: 0
        onSizeChanged: sync()
        Component.onCompleted: sync()
        function sync() {
            while (count < size)
                append({ slot: count })
            while (count > size)
                remove(count - 1)
        }
    }
    component NavButton: Item {
        id: nav
        property string icon
        property color ink: Style.text
        property real iconSize: 14
        property string tip
        signal clicked()
        width: 19
        height: 22
        Icon { hostWindow: controls.hostWindow; anchors.centerIn: parent; name: nav.icon; size: nav.iconSize; color: navMouse.containsMouse && nav.enabled ? Style.strong : nav.ink }
        MouseArea { id: navMouse; anchors.fill: parent; hoverEnabled: true; enabled: nav.enabled; onClicked: nav.clicked() }
        // Made on first hover (three of these on every property row).
        Loader { active: navMouse.containsMouse && nav.tip !== ""; sourceComponent: PTip { visible: navMouse.containsMouse; text: nav.tip } }
    }

    component SectionHeader: Rectangle {
        id: section
        property alias text: label.text
        // The clip whose span the lane shows here, as Premiere's clip bar
        // under the time ruler; null for none.
        property var clipData: null
        property bool audio: false
        width: parent ? parent.width : 0
        height: 25
        color: Style.panelAlt
        Text { id: label; x: 10; anchors.verticalCenter: parent.verticalCenter; color: Style.strong; font.family: Style.font; font.pixelSize: Style.body + 1 }
        Icon { hostWindow: controls.hostWindow; x: controls.leftWidth - 26; anchors.verticalCenter: parent.verticalCenter; name: "cornerUp"; size: 12; color: Style.text }
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
        Item {
            x: controls.leftWidth
            width: controls.laneWidth
            height: parent.height
            clip: true
            visible: controls.lanesShown
            Rectangle {
                objectName: "ecClipBar"
                visible: !!section.clipData && section.clipData.length > 0
                readonly property real from: controls.laneX(section.clipData ? section.clipData.start : 0)
                readonly property real to: controls.laneX(section.clipData ? section.clipData.start + section.clipData.length : 0)
                x: Math.max(0, from)
                width: Math.max(2, Math.min(parent.width, to) - x)
                y: 2
                height: parent.height - 5
                color: section.audio ? Style.audioClip : Qt.darker(Style.videoClip, 1.9)
                Text {
                    x: 5
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - 10
                    text: section.clipData ? (section.clipData.name || "") : ""
                    color: "white"
                    font.family: Style.font
                    font.pixelSize: Style.small + 1
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
            }
        }
    }

    // Lane geometry depends on key data, never on the interpolated value.
    function sameKeys(a, b) {
        if (a.length !== b.length)
            return false
        for (let i = 0; i < a.length; ++i) {
            const x = a[i], y = b[i]
            if (x !== y && (!x || !y || x.key !== y.key || x.keys !== y.keys))
                return false
        }
        return true
    }

    component BlockHeader: Rectangle {
        id: blockHeader
        // The lane geometry it lays out with: the panel's, or for a block
        // its slot's, which stops following while the block is off screen.
        property real leftW: controls.leftWidth
        property real laneW: controls.laneWidth
        property var lanes: controls.laneView
        function laneX(frame) { return controls.laneXIn(lanes, frame, laneW) }
        objectName: "effectBlockHeader"
        property string title
        property int indent: 0
        property bool fxEnabled: true
        property bool canToggle: true
        property bool removable: false
        property string blockKey
        property int clipId: controls.videoId
        property bool picked: false
        // The effect's keyframes, for the summary on the heading's lane.
        property var effectData: null
        readonly property bool collapsedNow: controls.collapsed[clipId + ":" + blockKey] === true
        property var laneEffect: null
        // Whether a key of this effect is picked: only then do its summary
        // dots look at the selection.
        readonly property bool hasPickedKeys: !!laneEffect && Ui.hasSelectedKeys(clipId, laneEffect.index)
        onEffectDataChanged: {
            const fx = effectData
            if (!fx || !laneEffect || fx.type !== laneEffect.type || fx.index !== laneEffect.index
                    || !controls.sameKeys(fx.params || [], laneEffect.params || []))
                laneEffect = fx
        }
        // One entry per time any property has a key: {frame, entries}.
        readonly property var summaryKeys: {
            const fx = laneEffect
            if (!fx || !fx.params)
                return []
            const byFrame = {}
            for (const p of fx.params)
                for (const k of p.keys || []) {
                    const at = Math.round(k.frame * 1000) / 1000
                    if (!byFrame[at])
                        byFrame[at] = { frame: k.frame, entries: [] }
                    byFrame[at].entries.push({ clipId: clipId, index: fx.index, type: fx.type, key: p.key, frame: k.frame, value: k.value, interpolation: k.interpolation })
                }
            return Object.values(byFrame).sort((a, b) => a.frame - b.frame)
        }
        signal toggled()
        signal reset()
        signal removed()
        signal pickedRequested(int modifiers)
        width: parent ? parent.width : 0
        height: 28
        color: picked ? Style.wash(0.25) : Style.panel
        // A click on the heading picks the effect for Remove Selected
        // Effect (Backspace) and Effect Enabled; dragging it onto a clip in
        // the timeline puts a copy of the effect, with its keys, there.
        MouseArea {
            id: headerMouse
            objectName: "ecEffectDrag"
            anchors.fill: parent
            // The panel scrolls (it's a Flickable): an up or down drag on a
            // heading is the effect's, to reorder it, not a scroll.
            preventStealing: true
            drag.target: blockHeader.effectData && blockHeader.effectData.type !== "text" ? Ui.dragProxy : null
            drag.threshold: 6
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onPressed: (event) => {
                Ui.activePanel = "effectControls"
                Ui.selectedKeys = []
                blockHeader.pickedRequested(event.button === Qt.RightButton ? -1 : event.modifiers)
                // Right-click: Premiere's effect menu (one, shared).
                if (event.button === Qt.RightButton) {
                    controls.openEffectMenu(blockHeader)
                    return
                }
                Ui.placeDragProxy(this, event.x, event.y)
            }
            onPositionChanged: (event) => { if (pressed) Ui.followPointer(this, event.x, event.y) }
            drag.onActiveChanged: {
                if (drag.active) {
                    const fx = blockHeader.effectData
                    Ui.beginMediaDrag({ name: blockHeader.title, type: fx.type, video: blockHeader.clipId === controls.videoId,
                                        fromClip: blockHeader.clipId, fromIndex: fx.index }, ["a1edit/effect"])
                    Ui.followPointer(headerMouse, headerMouse.mouseX, headerMouse.mouseY)
                } else {
                    Ui.endMediaDrag()
                }
            }
        }
        // One rule under each heading (one above as well doubled it against
        // the heading before).
        Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
        // Another of this clip's effects dropped on the heading moves there,
        // as dragging effects up and down does in Premiere.
        DropArea {
            id: reorderDrop
            objectName: "ecReorderDrop"
            anchors.fill: parent
            keys: ["a1edit/effect"]
            readonly property var dragged: Ui.dragMedia
            enabled: !!blockHeader.effectData && blockHeader.removable && !!dragged && dragged.fromClip === blockHeader.clipId
                     && dragged.fromIndex !== blockHeader.effectData.index
            onDropped: (drop) => {
                timeline.moveEffect(blockHeader.clipId, dragged.fromIndex, blockHeader.effectData.index)
                drop.accept()
            }
        }
        // A mask heading dropped on another effect's heading of the same
        // clip moves the mask there with its keys (Premiere 26's drag a
        // mask onto an effect; onto Masks it goes back to unassigned).
        DropArea {
            id: maskDrop
            objectName: "ecMaskDrop"
            anchors.fill: parent
            keys: ["a1edit/mask"]
            readonly property var dragged: Ui.dragMedia
            enabled: !!blockHeader.effectData && !!dragged && dragged.fromClip === blockHeader.clipId
                     && dragged.fromIndex !== blockHeader.effectData.index
                     && timeline.effectTakesMasks(blockHeader.clipId, blockHeader.effectData.index)
            onDropped: (drop) => {
                const to = timeline.moveMask(blockHeader.clipId, dragged.fromIndex, dragged.slot, blockHeader.effectData.index)
                if (to.slot !== undefined)
                    Ui.pickMask(blockHeader.clipId, to.effect, to.slot)
                drop.accept()
            }
        }
        Rectangle {
            visible: maskDrop.containsDrag
            anchors.fill: parent
            color: "transparent"
            border.color: Style.accent
            border.width: 2
        }
        Rectangle {
            visible: reorderDrop.containsDrag
            width: parent.width
            height: 2
            y: reorderDrop.dragged && reorderDrop.dragged.fromIndex < (blockHeader.effectData ? blockHeader.effectData.index : 0) ? parent.height - 2 : 0
            color: Style.accent
        }
        Row {
            anchors.verticalCenter: parent.verticalCenter
            x: 2 + blockHeader.indent
            spacing: 0
            IconButton { hostWindow: controls.hostWindow;
                width: 24
                icon: controls.collapsed[blockHeader.clipId + ":" + blockHeader.blockKey] ? "chevronRight" : "chevronDown"
                iconSize: 14
                tip: qsTr("Collapse or Expand Effect")
                onClicked: {
                    const next = Object.assign({}, controls.collapsed)
                    const key = blockHeader.clipId + ":" + blockHeader.blockKey
                    next[key] = !next[key]
                    controls.collapsed = next
                }
            }
            IconButton { hostWindow: controls.hostWindow;
                width: 28
                icon: "fx"
                iconSize: 17
                enabled: blockHeader.canToggle
                tint: blockHeader.fxEnabled ? Style.text : Style.textFaint
                tip: qsTr("Toggle the effect on or off")
                onClicked: blockHeader.toggled()
            }
            Text {
                anchors.verticalCenter: parent.verticalCenter
                leftPadding: 4
                text: blockHeader.title
                color: blockHeader.fxEnabled ? Style.strong : Style.textFaint
                font.family: Style.font
                font.pixelSize: Style.body + 1
            }
        }
        // Summary keyframes: every time the effect has a key, on its
        // heading's lane, so a collapsed effect still shows its timing.
        // Click picks all the keys there, drag moves them together,
        // double-click goes there.
        // A Behavior's block (BehaviorBlock.qml): drag to move or trim it.
        Loader {
            x: blockHeader.leftW
            z: 2
            width: blockHeader.laneW
            height: parent.height
            clip: true
            active: controls.lanesShown && !!blockHeader.effectData && String(blockHeader.effectData.type).startsWith("behavior")
            sourceComponent: BehaviorBlock {
                view: controls
                clipId: blockHeader.clipId
                effectIndex: blockHeader.effectData ? blockHeader.effectData.index : -1
            }
        }
        Item {
            id: summaryLane
            objectName: "summaryLane"
            x: blockHeader.leftW
            width: blockHeader.laneW
            height: parent.height
            clip: true
            visible: blockHeader.summaryKeys.length > 0
            // Keyed by count: a new list on every edit or playhead step
            // remade every dot; now they take their new entry.
            Repeater {
                model: CountModel { size: blockHeader.summaryKeys.length }
                Item {
                    id: summaryKey
                    objectName: "summaryKey"
                    required property int index
                    readonly property var modelData: blockHeader.summaryKeys[index] || ({ frame: 0, entries: [] })
                    readonly property bool picked: blockHeader.hasPickedKeys && (Ui.selectedKeys, modelData.entries.every(e => Ui.isKeySelected(e.clipId, e.index, e.key, e.frame)))
                    readonly property real shownFrame: modelData.frame + (picked && controls.keyDragging ? controls.keyDrag : 0)
                    x: blockHeader.laneX(shownFrame) - width / 2
                    width: 12
                    height: parent.height
                    // Premiere's summary mark: a small dot.
                    Rectangle {
                        anchors.centerIn: parent
                        width: summaryMouse.containsMouse || summaryMouse.pressed ? 9 : 8
                        height: width
                        radius: width / 2
                        color: summaryKey.picked ? Style.accent : summaryMouse.containsMouse ? Style.strong : Style.gray(0.62)
                        border.width: 1
                        border.color: Style.keyEdge
                    }
                    MouseArea {
                        id: summaryMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        preventStealing: true
                        cursorShape: pressed ? Qt.SizeHorCursor : Qt.PointingHandCursor
                        property real pressFrame
                        onPressed: (event) => {
                            Ui.activePanel = "effectControls"
                            pressFrame = controls.frameAtLane(mapToItem(summaryLane, event.x, 0).x)
                            Ui.selectedKeys = (event.modifiers & Qt.ShiftModifier) ? Ui.selectedKeys.concat(summaryKey.modelData.entries) : summaryKey.modelData.entries
                        }
                        onPositionChanged: (event) => {
                            if (!pressed)
                                return
                            const at = controls.frameAtLane(mapToItem(summaryLane, event.x, 0).x)
                            if (!controls.keyDragging && Math.abs(at - pressFrame) < 1)
                                return
                            const landed = controls.snapKeyFrame(summaryKey.modelData.frame + at - pressFrame, (event.modifiers & Qt.ShiftModifier) !== 0)
                            controls.keyDrag = landed - summaryKey.modelData.frame
                            controls.keyDragging = true
                        }
                        onReleased: controls.finishKeyDrag()
                        onCanceled: { controls.keyDrag = 0; controls.keyDragging = false; controls.keyHint = "" }
                        onDoubleClicked: program.seek(Math.round(summaryKey.modelData.frame))
                    }
                }
            }
        }
        Row {
            x: blockHeader.leftW - width - 4
            anchors.verticalCenter: parent.verticalCenter
            // Surprise Me on the modern effects: a random new look per click.
            IconButton { hostWindow: controls.hostWindow;
                objectName: "ecSurprise"
                visible: !!blockHeader.effectData && timeline.canSurprise(blockHeader.effectData.type)
                icon: "dice"; iconSize: 15; tip: qsTr("Surprise Me")
                onClicked: timeline.surpriseEffect(blockHeader.clipId, blockHeader.effectData.index, program.position)
            }
            IconButton { hostWindow: controls.hostWindow; visible: blockHeader.canToggle; icon: "star"; iconSize: 14; tip: qsTr("Save Preset…"); onClicked: Ui.run("internal.savePreset:" + blockHeader.clipId + ":" + blockHeader.blockKey) }
            IconButton { hostWindow: controls.hostWindow; visible: blockHeader.removable; icon: "trash"; iconSize: 15; tip: qsTr("Remove Effect"); onClicked: blockHeader.removed() }
            IconButton { hostWindow: controls.hostWindow; visible: blockHeader.canToggle; icon: "resetArrow"; iconSize: 14; tint: Style.textDim; tip: qsTr("Reset Effect"); onClicked: blockHeader.reset() }
        }
    }

    component EffectBlock: Column {
        id: block
        // The lane geometry it lays out with: the panel's, or for a block
        // its slot's, which stops following while the block is off screen.
        property real leftW: controls.leftWidth
        property real laneW: controls.laneWidth
        property var lanes: controls.laneView
        function laneX(frame) { return controls.laneXIn(lanes, frame, laneW) }
        property int clipId
        // The most main rows made (EffectSlot.rowCap); the rest wait under
        // a spacer of their height.
        property int rowCap: controls.allRows
        readonly property int rowsWanted: rowRepeater.needed
        readonly property int rowsMade: rowRepeater.count
        // The clip's effect as Ui.shareClip hands it out: the same object
        // while it's unchanged. A var property notifies on every write, the
        // same object or not, so fx takes it only when it's another one: an
        // edit to one effect no longer rebuilds every block's rows (20
        // blocks re-ran rowsFor and their row bindings on each drag step).
        // Bound at first, so the block is made for its effect (made for an
        // empty one first, the first selection of a heavy clip took 30 ms
        // more); onCompleted ends the binding.
        property var fxIn: controls.noFx
        onFxInChanged: {
            if (fx === fxIn)
                return
            // A playhead step over keyframes: only numbers moved. The block
            // keeps its effect and rows, and the moved numbers come from
            // `live` (rowsFor and every keyed row's bindings re-ran on each
            // step, 6 ms of a heavy clip's step).
            const step = controls.valueStep(block, fx, fxIn)
            if (step) {
                live = step
                return
            }
            fx = fxIn
            live = null
        }
        property var fx: fxIn
        // The numbers that moved since `fx` (param key -> value), or null.
        property var live: null
        // valueStep's note of the params block.rows show as numbers.
        property var shownFor: null
        property var shownKeys: null
        // An audio effect lists Bypass, Custom Setup and Channel Map, then
        // its own parameters under Individual Parameters, as Premiere does.
        readonly property bool audioFx: clipId === controls.audioId && fx.intrinsic === false && fx.missing !== true && fx.video !== true
        readonly property var bypassParam: audioFx && fx.params ? (fx.params.find(p => p.key === "bypass") || null) : null
        // Follow the block when it moves. An index-based cache would
        // compare every shifted row to the neighbouring effect instead.
        readonly property var rowMemo: ({})
        readonly property var rows: {
            // Only a Color panel Adjustment or mask reads the clip's other
            // effects: any other block doesn't depend on clipData, so an
            // edit to one effect doesn't rebuild every block's rows.
            const others = fx && (fx.type === "colorMode" || fx.type === "colorMask") ? clipData.effects : null
            let all = fx && fx.params ? controls.rowsFor(fx, others) : []
            // A twirled-shut mask keeps only its heading.
            const shut = (k) => controls.collapsed[controls.maskGroupKey(clipId, fx.index, k)] === true
            if (all.some(r => r.kind === "maskHeader" && shut(r.slot)))
                all = all.filter(r => r.kind === "maskHeader" || r.kind === "maskTools" || !r.slot || !shut(r.slot))
            if (bypassParam)
                all = all.filter(r => r.param !== bypassParam)
            if (controls.needle !== "" && !nameMatches)
                all = all.filter(r => r.kind !== "heading" && controls.rowName(r).indexOf(controls.needle) >= 0)
            if (!controls.onlyKeyframed)
                return controls.reuseRows(rowMemo, all)
            return controls.reuseRows(rowMemo, all.filter(r => (r.kind === "param" || r.kind === "pair" || r.kind === "check")
                                   && (r.kind === "pair" ? r.params : [r.param]).some(p => p && p.animated)))
        }
        readonly property string individualKey: clipId + ":" + fx.index + ":individual"
        // Filter Properties (keyframed only) opens the group, so its keys show.
        readonly property bool individualOpen: !audioFx || controls.onlyKeyframed || controls.needle !== "" || controls.expanded[individualKey] === true
        readonly property bool open: controls.needle !== "" || !controls.collapsed[clipId + ":" + fx.index]
        readonly property bool nameMatches: controls.needle !== "" && String(fx.instanceName || fx.name || "").toLowerCase().indexOf(controls.needle) >= 0
        property var clipData: clipId === controls.videoId ? controls.videoClip : controls.audioClip
        // Past the shown clip's effects, being taken down: rows read no
        // panel state that moves with the selection.
        property bool leaving: false
        // Scalars the rows read: these notify only when the value moves, the
        // objects above are new on every edit.
        readonly property int fxIndex: fx.index
        readonly property string fxType: fx.type
        readonly property bool clipLocked: clipData.locked === true
        // Hands each row its entry when that entry is a different object.
        // Remove Background splits its rows around its setup and its
        // colors: the mask tools and Method above the brushes (Method
        // decides what they are), Background Color, Gradient End and
        // Background Image right under the Background choice.
        readonly property int lead: leadOf(rows)
        readonly property int mid: midOf(rows)
        function leadOf(list) {
            if (fxType !== "bgRemove")
                return 0
            let n = 0
            while (n < list.length && (list[n].kind === "maskTools" || (list[n].param && list[n].param.key === "method")))
                ++n
            return n
        }
        function midOf(list) {
            // Keep Opacity and Blend Mode in their own two rows as masks
            // appear and disappear above them. Filters may omit either.
            if (fxType === "opacity" && list.length >= 2
                    && list[list.length - 2].param?.key === "opacity"
                    && list[list.length - 1].param?.key === "blend")
                return list.length - 2
            if (fxType !== "bgRemove")
                return list.length
            const at = list.findIndex(r => r.param && r.param.key === "background")
            return at < 0 ? list.length : Math.max(leadOf(list), at + 1)
        }
        function syncRows() {
            const sync = (repeater, offset, end) => {
                for (let i = 0; i < repeater.count; ++i) {
                    const item = repeater.itemAt(i)
                    if (item)
                        item.assignRow(offset + i < end ? rows[offset + i] : null)
                }
            }
            // Worked out here, not read from lead and mid: their bindings
            // may not have caught up with rows yet.
            const first = leadOf(rows), last = midOf(rows)
            sync(leadRepeater, 0, first)
            sync(rowRepeater, first, last)
            sync(tailRepeater, last, rows.length)
        }
        onRowsChanged: syncRows()
        Component.onCompleted: fx = fxIn
        // The Color panel's Adjustments sit under a Color Mode Effect >
        // Clip heading, each mask under its Adjustment.
        readonly property bool adjustment: fx.type === "colorMode" && !!fx.instance
        readonly property bool firstAdjustment: adjustment && (clipData.effects || []).findIndex(e => e.type === "colorMode" && !!e.instance) === fx.index
        width: parent ? parent.width : 0
        // The unassigned Masks holder shows only while it holds a mask.
        visible: included
        readonly property bool included: (!controls.onlyKeyframed || rows.length > 0 || (bypassParam !== null && bypassParam.animated)) && !(fx.type === "colorMask" && controls.collapsed[clipId + ":" + fx.adjustment])
                 && (controls.needle === "" || nameMatches || rows.length > 0)
                 && (fx.type !== "masks" || rows.some(r => r.kind === "maskHeader"))

        Repeater {
            model: block.firstAdjustment ? [qsTr("Color Mode Effect"), qsTr("Clip")] : []
            Rectangle {
                id: groupHeading
                required property string modelData
                required property int index
                width: block.width
                height: 24
                color: Style.panel
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
                Row {
                    x: 8 + groupHeading.index * 14
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 6
                    Icon { hostWindow: controls.hostWindow; anchors.verticalCenter: parent.verticalCenter; name: groupHeading.index === 0 ? "fx" : "chevronDown"; size: 13; color: Style.textDim }
                    Text { anchors.verticalCenter: parent.verticalCenter; text: groupHeading.modelData; color: Style.strong; font.pixelSize: Style.body + 1 }
                }
            }
        }

        BlockHeader {
            leftW: block.leftW
            laneW: block.laneW
            lanes: block.lanes
            title: block.fx.name || ""
            indent: block.fx.type === "colorMask" ? 40 : block.adjustment ? 26 : 0
            picked: controls.isEffectPicked(block.clipId, block.fx.index)
            onPickedRequested: (modifiers) => {
                const me = { clipId: block.clipId, index: block.fx.index }
                const already = controls.isEffectPicked(me.clipId, me.index)
                if (modifiers >= 0 && (modifiers & (Qt.ControlModifier | Qt.ShiftModifier)) && controls.selectedEffect && controls.selectedEffect.clipId === me.clipId) {
                    // Cmd or Shift-click: in or out of the picked effects.
                    const rest = controls.selectedEffects.filter(e => !(e.clipId === me.clipId && e.index === me.index))
                    controls.selectedEffects = already ? rest : rest.concat([me])
                    controls.selectedEffect = controls.selectedEffects.length > 0 ? controls.selectedEffects[controls.selectedEffects.length - 1] : null
                    return
                }
                // A right-click on one of several picked keeps them all.
                if (!(modifiers < 0 && already))
                    controls.selectedEffects = [me]
                controls.selectedEffect = me
                // A Color panel mask shows in the Program Monitor.
                if (block.fx.type === "colorMask")
                    Ui.pickMask(block.clipId, block.fx.index)
            }
            fxEnabled: block.fx.enabled === true
            removable: !block.fx.intrinsic
            blockKey: String(block.fx.index)
            clipId: block.clipId
            effectData: block.fx
            onToggled: timeline.setEffectEnabled(block.clipId, block.fx.index, !block.fx.enabled)
            onReset: timeline.resetEffect(block.clipId, block.fx.index)
            // An Adjustment's masks go with it.
            onRemoved: {
                const removedBgRemove = block.fx.type === "bgRemove"
                const removedClipId = block.clipId
                const removedIndex = block.fx.index
                if (block.fx.type === "colorMode")
                    timeline.removeColorAdjustment(removedClipId, removedIndex)
                else
                    timeline.removeEffect(removedClipId, removedIndex)
                if (removedBgRemove && (Ui.tool === "matteInclude" || Ui.tool === "matteExclude"))
                    Ui.tool = "select"
                if (controls.selectedEffect && controls.selectedEffect.clipId === removedClipId && controls.selectedEffect.index === removedIndex)
                    controls.selectedEffect = null
                if (Ui.maskClip === removedClipId && Ui.maskEffect === removedIndex) {
                    Ui.pickMask(0, -1)
                    if (Ui.maskDrawClip === removedClipId)
                        Ui.maskDrawClip = 0
                }
            }
        }
        Column {
            visible: block.open
            width: parent.width
            topPadding: 2
            bottomPadding: 4

            // An effect this version doesn't have: kept, drawn as nothing.
            Item {
                objectName: "ecMissingEffect"
                visible: block.fx.missing === true
                width: block.width
                height: visible ? missingText.implicitHeight + 10 : 0
                Icon { hostWindow: controls.hostWindow; id: missingIcon; x: 26; y: 6; name: "warning"; size: 13; color: Style.warning }
                Text {
                    id: missingText
                    x: 46
                    y: 5
                    width: parent.width - x - 10
                    wrapMode: Text.Wrap
                    text: qsTr("This effect isn't available in this version, so it doesn't render. Its settings stay in the project; delete it or open the project where it was made.")
                    color: Style.warning
                    font.family: Style.font
                    font.pixelSize: Style.body
                }
            }

            // Audio effects as Premiere lists them: Bypass (a switch I can
            // keyframe), Custom Setup (the Clip Fx Editor), Channel Map, and
            // the effect's own controls folded under Individual Parameters.
            Loader {
                active: block.audioFx
                visible: active
                width: parent.width
                sourceComponent: Column {
                    PropertyRow {
                        leftW: block.leftW
                        laneW: block.laneW
                        lanes: block.lanes
                        leaving: block.leaving
                        objectName: "ecBypass"
                        visible: block.bypassParam !== null && (!controls.onlyKeyframed || block.bypassParam.animated)
                        height: visible ? 26 : 0
                        row: block.bypassParam ? { kind: "check", param: block.bypassParam, label: qsTr("Bypass") } : ({})
                        clipId: block.clipId
                        effectIndex: block.fx.index
                        effectType: block.fx.type
                        locked: block.clipData.locked === true
                    }
                    Item {
                        visible: !controls.onlyKeyframed
                        width: block.leftW
                        height: visible ? 26 : 0
                        Text { x: 52; anchors.verticalCenter: parent.verticalCenter; text: qsTr("Custom Setup"); color: Style.text; font.family: Style.font; font.pixelSize: Style.body + 1 }
                        PButton {
                            objectName: "customSetup"
                            x: 164
                            anchors.verticalCenter: parent.verticalCenter
                            implicitHeight: 20
                            compact: true
                            text: qsTr("Edit…")
                            onClicked: Ui.openClipFx(block.clipId, block.fx.index)
                        }
                    }
                    Item {
                        visible: !controls.onlyKeyframed
                        width: block.leftW
                        height: visible ? 26 : 0
                        Text { x: 52; anchors.verticalCenter: parent.verticalCenter; text: qsTr("Channel Map"); color: Style.text; font.family: Style.font; font.pixelSize: Style.body + 1 }
                        PButton {
                            objectName: "channelMapButton"
                            x: 164
                            anchors.verticalCenter: parent.verticalCenter
                            implicitHeight: 20
                            compact: true
                            text: qsTr("Re-map…")
                            enabled: block.clipData.locked !== true
                            onClicked: channelMapDialog.openFor(block.clipId, block.fx)
                        }
                    }
                    Item {
                        objectName: "individualParams"
                        visible: !controls.onlyKeyframed
                        width: block.leftW
                        height: visible ? 26 : 0
                        readonly property bool open: block.individualOpen
                        function toggle() { controls.toggleExpanded(block.individualKey) }
                        IconButton { hostWindow: controls.hostWindow;
                            x: 26
                            anchors.verticalCenter: parent.verticalCenter
                            width: 20
                            icon: block.individualOpen ? "chevronDown" : "chevronRight"
                            iconSize: 13
                            tint: Style.text
                            tip: block.individualOpen ? qsTr("Hide the parameters") : qsTr("Show the parameters")
                            onClicked: parent.toggle()
                        }
                        Text {
                            x: 52
                            anchors.verticalCenter: parent.verticalCenter
                            text: qsTr("Individual Parameters")
                            color: Style.text
                            font.family: Style.font
                            font.pixelSize: Style.body + 1
                        }
                        MouseArea { x: 52; width: 160; height: parent.height; onClicked: parent.toggle() }
                    }
                }
            }

            Column {
                visible: block.individualOpen
                width: parent.width

                Loader {
                    active: block.audioFx
                    visible: active
                    width: parent.width
                    sourceComponent: Column {
                        // EQs and filters draw their response under Custom Setup, live
                        // as their values change (audiorack::response, as the editor uses).
                        Item {
                            id: curveBox
                            readonly property bool audioFx: block.clipId === controls.audioId && block.fx.intrinsic === false
                            readonly property var hz: { const out = []; for (let i = 0; i < 96; ++i) out.push(20 * Math.pow(1000, i / 95)); return out }
                            readonly property var values: { const v = {}; for (const p of block.fx.params || []) v[p.key] = p.value; return v }
                            readonly property var db: audioFx ? audioTap.response(block.fx.type, values, hz) : []
                            objectName: "fxResponse"
                            visible: db.length > 0
                            width: block.leftW
                            height: visible ? 78 : 0
                            onDbChanged: curve.requestPaint()
                            Rectangle {
                                x: 48; y: 4
                                width: parent.width - 56; height: 68
                                color: Style.panelAlt
                                border.color: Style.border
                                radius: 2
                                Canvas {
                                    id: curve
                                    anchors.fill: parent
                                    anchors.margins: 1
                                    onPaint: {
                                        const ctx = getContext("2d")
                                        ctx.reset()
                                        const d = curveBox.db
                                        if (!d.length)
                                            return
                                        // ±12 dB unless the curve needs more (to ±48).
                                        let most = 12
                                        for (const v of d) most = Math.max(most, Math.min(48, Math.ceil(Math.abs(v) / 6) * 6))
                                        const y = (v) => height / 2 - Math.max(-most, Math.min(most, v)) / most * (height / 2 - 2)
                                        ctx.strokeStyle = Style.border
                                        ctx.lineWidth = 1
                                        for (const f of [100, 1000, 10000]) {
                                            const x = Math.log(f / 20) / Math.log(1000) * width
                                            ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, height); ctx.stroke()
                                        }
                                        ctx.beginPath(); ctx.moveTo(0, height / 2); ctx.lineTo(width, height / 2); ctx.stroke()
                                        ctx.strokeStyle = Style.accent
                                        ctx.lineWidth = 1.5
                                        ctx.beginPath()
                                        for (let i = 0; i < d.length; ++i) {
                                            const x = i / (d.length - 1) * width
                                            if (i === 0) ctx.moveTo(x, y(d[i])); else ctx.lineTo(x, y(d[i]))
                                        }
                                        ctx.stroke()
                                        ctx.fillStyle = Style.textFaint
                                        ctx.font = "9px '" + Style.font + "'"
                                        ctx.fillText("+" + most, 2, 9)
                                        ctx.fillText("-" + most, 2, height - 2)
                                    }
                                }
                            }
                        }

                        // Built-in presets of an audio effect (Premiere's Presets menu in the header).
                        RowLayout {
                            id: presetRow
                            readonly property var list: block.clipId === controls.audioId && block.fx.intrinsic === false ? audioTap.presets(block.fx.type) : []
                            visible: list.length > 0
                            width: block.leftW
                            height: 26
                            spacing: 6
                            Item { Layout.preferredWidth: 46 }
                            Text { Layout.preferredWidth: 106; text: qsTr("Presets"); color: Style.text; font.pixelSize: Style.body + 1 }
                            PComboBox {
                                objectName: "effectPresetBox"
                                Layout.preferredWidth: 180
                                displayText: qsTr("Choose…")
                                model: presetRow.list.map(p => p.name)
                                onActivated: (index) => timeline.setParams(block.clipId, block.fx.index, presetRow.list[index].values, program.position, qsTr("Apply Preset"))
                            }
                            Item { Layout.fillWidth: true }
                        }
                    }
                }

                // Remove Background's mask tools and Method, above its setup.
                Column {
                    id: leadHost
                    width: parent.width
                    Repeater {
                        id: leadRepeater
                        model: block.open ? block.lead : 0
                        delegate: rowDelegate
                    }
                }
                // Remove Background: the subject brushes, clean plate and analysis.
                Loader {
                    active: block.fx.type === "bgRemove"
                    visible: active
                    width: block.leftW
                    sourceComponent: MatteSetup {
                        clipId: block.clipId
                        effectIndex: block.fx.index
                        fx: block.fx
                        leftWidth: block.leftW
                    }
                }

                // Pixel Motion Blur: how far its background render is, and Render
                // Now for a clip the monitors haven't reached (or a failed render).
                Loader {
                    active: block.fx.type === "pixelMotionBlur"
                    visible: active
                    width: block.leftW
                    sourceComponent: RowLayout {
                        objectName: "pixelBlurStatus"
                        // Read again as the effect changes and as the render moves.
                        readonly property var status: {
                            block.fx
                            mediaJobs.busy
                            mediaJobs.progress
                            mediaJobs.queued
                            return timeline.pixelBlurStatus(block.clipId)
                        }
                        readonly property string state: status.state || "off"
                        width: block.leftW
                        height: 26
                        spacing: 6
                        Item { Layout.preferredWidth: 46 }
                        Text { Layout.preferredWidth: 106; text: qsTr("Status"); color: Style.text; font.pixelSize: Style.body + 1 }
                        Text {
                            objectName: "pixelBlurState"
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            font.pixelSize: Style.small
                            color: parent.state === "failed" ? Style.danger : Style.textDim
                            text: parent.state === "ready" ? qsTr("Rendered; plays from the cache")
                                : parent.state === "rendering" ? qsTr("Rendering %1%").arg(Math.round((parent.status.progress || 0) * 100))
                                : parent.state === "waiting" ? qsTr("Waiting to render")
                                : parent.state === "stabilizing" ? qsTr("Waits for Warp Stabilizer")
                                : parent.state === "failed" ? qsTr("Render failed or stopped")
                                : parent.state === "idle" ? qsTr("Renders when the clip is shown or exported")
                                : qsTr("Nothing to blur (shutter closed)")
                        }
                        PButton {
                            objectName: "pixelBlurRender"
                            compact: true
                            implicitHeight: 20
                            visible: parent.state === "idle" || parent.state === "failed" || parent.state === "waiting"
                            text: parent.state === "failed" ? qsTr("Retry") : qsTr("Render Now")
                            onClicked: timeline.renderPixelBlur(block.clipId)
                            PTip { visible: parent.hovered; text: qsTr("Render the blurred footage now, in the background") }
                        }
                    }
                }

                // Text, colors and choices (titles, tints, keys): before the
                // numbers, or for Remove Background under its Background choice.
                Component {
                    id: stringSection
                    Column {
                        width: parent ? parent.width : 0
                        Repeater {
                            id: stringRows
                            // Lumetri's curves and looks have their own editors in Lumetri
                            // Color; other effects' curves (Luma Curve, RGB Curves) show here.
                            readonly property var shown: block.fx.strings ? block.fx.strings.filter(s => s.kind !== "look" && s.kind !== "hidden" && (s.kind !== "curve" || block.fx.type !== "lumetri")
                                                                                          && (block.fx.type !== "particles" || s.key !== "sprite" || controls.particleRowShown("sprite", controls.paramsByKey(block.fx)))) : []
                            model: shown.length
                            // As the property rows: a row gets its entry only when that
                            // entry is a different object (shareClip keeps unchanged ones).
                            onShownChanged: {
                                for (let i = 0; i < count; ++i) {
                                    const item = itemAt(i)
                                    const next = shown[i] || ({})
                                    if (item && item.entry !== next)
                                        item.entry = next
                                }
                            }
                            Item {
                                id: stringRow
                                required property int index
                                property var entry: ({})
                                Component.onCompleted: entry = stringRows.shown[index] || ({})
                                readonly property bool tall: entry.kind === "text" || entry.kind === "curve" || entry.kind === "gradient"
                                width: block.leftW + block.laneW
                                height: entry.kind === "text" ? Math.max(40, (stringEditor.item ? stringEditor.item.implicitHeight : 34) + 6) : entry.kind === "curve" ? 150 : entry.kind === "gradient" ? 58 : 28
                                // A keyframed color's keys in the lane, as a number's:
                                // its stopwatch used to key it with nothing to see,
                                // pick or drag on the right.
                                // Ruled as the properties are.
                                Rectangle { anchors.bottom: parent.bottom; width: block.leftW; height: 1; color: Style.line; opacity: 0.55 }
                                ColorKeyLane {
                                    visible: stringRow.entry.kind === "color" && stringRow.entry.animated === true && controls.lanesShown
                                    x: block.leftW
                                    width: block.laneW
                                    height: parent.height
                                    clipId: block.clipId
                                    effectIndex: block.fx.index
                                    effectType: block.fx.type
                                    entry: stringRow.entry
                                }
                            RowLayout {
                                width: block.leftW
                                height: parent.height
                                spacing: 6
                                Item {
                                    Layout.preferredWidth: 46
                                    Layout.preferredHeight: 22
                                    Layout.alignment: stringRow.tall ? Qt.AlignTop : Qt.AlignVCenter
                                    // A color's stopwatch, as a number's: keys it over time.
                                    IconButton { hostWindow: controls.hostWindow;
                                        objectName: "ecColorStopwatch"
                                        x: 25
                                        width: 24
                                        visible: entry.kind === "color"
                                        icon: entry.animated === true ? "stopwatchOn" : "stopwatch"
                                        iconSize: 17
                                        checked: entry.animated === true
                                        tint: Style.text
                                        tip: qsTr("Toggle animation")
                                        onClicked: timeline.setColorAnimated(block.clipId, block.fx.index, entry.key, entry.animated !== true, program.position)
                                    }
                                }
                                Text {
                                    Layout.preferredWidth: 106
                                    // Beside a one-line editor (color, file, font, choice) as a
                                    // property's name; at the top of a tall one.
                                    Layout.alignment: stringRow.tall ? Qt.AlignTop : Qt.AlignVCenter
                                    Layout.topMargin: stringRow.tall ? 5 : 0
                                    text: entry.label || ""
                                    color: Style.text
                                    font.pixelSize: Style.body + 1
                                    elide: Text.ElideRight
                                }
                                Loader {
                                    id: stringEditor
                                    Layout.fillWidth: true
                                    Layout.rightMargin: 10
                                    Layout.preferredHeight: item ? Math.max(item.implicitHeight, item.height) : 0
                                    Layout.alignment: stringRow.tall ? Qt.AlignTop : Qt.AlignVCenter
                                    sourceComponent: entry.kind === "text" ? textEditor : entry.kind === "color" ? colorEditor : entry.kind === "font" ? fontEditor
                                                   : entry.kind === "file" ? fileEditor
                                                   : entry.kind === "noiseProfile" ? noiseProfileEditor
                                                   : entry.kind === "gradient" ? gradientEditor
                                                   : entry.kind === "curve" ? curveEditor : choiceEditor
                                    onLoaded: { item.entry = Qt.binding(() => stringRow.entry); item.clipId = block.clipId; item.effectIndex = Qt.binding(() => block.fxIndex) }
                                }
                            }
                            }
                        }
                    }
                }
                Loader {
                    active: block.fxType !== "bgRemove"
                    visible: active
                    width: parent.width
                    sourceComponent: stringSection
                }

                Component {
                    id: rowDelegate
                    Column {
                        id: rowColumn
                        required property int index
                        // Where its entry is in block.rows: each repeater shows a stretch.
                        readonly property int at: index + (parent === leadHost ? 0 : parent === tailHost ? block.mid : block.lead)
                        // A row may belong to another effect (colorModeRows).
                        // Set by the block, and only when this row's object
                        // changed (block.syncRows): bound to block.rows, every
                        // row re-ran its bindings on each edit of any one value
                        // (46 rows of a text layer, most of a graphic edit).
                        property bool parked: true
                        visible: !parked
                        enabled: !parked
                        property var rowData: ({})
                        function assignRow(next) {
                            if (next && rowData !== next)
                                rowData = next
                            parked = !next
                        }
                        function bindRow() {
                            assignRow(parent === tailHost || parent === leadHost || at < block.mid
                                      ? block.rows[at] : null)
                        }
                        Component.onCompleted: bindRow()
                        onAtChanged: bindRow()
                        readonly property int fxIndex: rowData.fxIndex !== undefined ? rowData.fxIndex : block.fxIndex
                        width: parent ? parent.width : 0
                        PropertyRow {
                            id: propertyRow
                            leftW: block.leftW
                            laneW: block.laneW
                            lanes: block.lanes
                            leaving: block.leaving
                            row: rowColumn.rowData
                            live: propertyRow.animated ? block.live : null
                            clipId: block.clipId
                            effectIndex: rowColumn.fxIndex
                            effectType: rowColumn.rowData.fxType || block.fxType
                            locked: block.clipLocked
                        }
                        // Twirled open: the Value and Velocity graphs.
                        Loader {
                            active: propertyRow.open && !propertyRow.animated
                            visible: active
                            width: block.leftW
                            height: active ? 28 : 0
                            sourceComponent: Item {
                                readonly property var p: propertyRow.params[0]
                                PSlider {
                                    objectName: "ecSlider"
                                    x: 164
                                    width: Math.max(60, block.leftW - 164 - 40)
                                    anchors.verticalCenter: parent.verticalCenter
                                    from: parent.p ? parent.p.min : 0
                                    to: parent.p ? parent.p.max : 1
                                    value: parent.p ? parent.p.value : 0
                                    centered: from < 0 && to > 0
                                    resetValue: parent.p && parent.p.defaultValue !== undefined ? parent.p.defaultValue : NaN
                                    enabled: !propertyRow.locked
                                    onMoved: timeline.setParam(propertyRow.clipId, propertyRow.effectIndex, parent.p.key, value, program.position)
                                }
                            }
                        }
                        Loader {
                            active: propertyRow.open && propertyRow.animated
                            visible: active
                            width: parent.width
                            sourceComponent: KeyframeGraph {
                                clipId: block.clipId
                                effectIndex: rowColumn.fxIndex
                                paramKeys: propertyRow.params.filter(p => p && p.animated).map(p => p.key)
                                laneLeft: block.leftW
                                laneWidth: block.laneW
                                clipStart: block.lanes.clipStart + block.lanes.viewStart * block.lanes.clipLength
                                clipLength: block.lanes.viewSpan * block.lanes.clipLength
                                keyFirst: block.lanes.clipStart
                                keyLast: block.lanes.clipStart + block.lanes.clipLength - 1
                                snapFrame: (frame, force) => controls.snapKeyFrame(frame, force)
                                locked: propertyRow.locked
                            }
                        }
                    }
                }
                Repeater {
                    id: rowRepeater
                    // Opacity stays on every video clip. Keep a bounded set
                    // of row shells for its masks across clip selections.
                    // Park unused controls hidden and disabled so their
                    // loaders survive the trip through an unmasked clip.
                    property int spare: 0
                    readonly property int needed: block.open ? Math.max(0, block.mid - block.lead) : 0
                    onNeededChanged: if (block.fxType === "opacity" && needed > spare) spare = Math.min(16, needed)
                    model: CountModel { size: Math.min(block.rowCap, Math.max(rowRepeater.needed, rowRepeater.spare)) }
                    delegate: rowDelegate
                }
                Item {
                    width: 1
                    height: Math.max(0, rowRepeater.needed - block.rowCap) * 26
                    visible: height > 0
                }
                Loader {
                    active: block.fxType === "bgRemove"
                    visible: active
                    width: parent.width
                    sourceComponent: stringSection
                }
                Column {
                    id: tailHost
                    width: parent.width
                    Repeater {
                        id: tailRepeater
                        model: block.open ? block.rows.length - block.midOf(block.rows) : 0
                        delegate: rowDelegate
                    }
                }
            }
            // Premiere's footer: how many channels the effect takes in and
            // gives out on this clip (its layout and Channel Map).
            Text {
                objectName: "ecInOut"
                visible: block.audioFx && !controls.onlyKeyframed
                x: 52
                height: visible ? 22 : 0
                verticalAlignment: Text.AlignVCenter
                readonly property var io: visible ? (timeline.historyIndex, block.fx, timeline.effectChannels(block.clipId, -1, block.fx.index)) : ({})
                text: io.in !== undefined ? qsTr("In: %1 | Out: %2").arg(io.in).arg(io.out) : ""
                color: Style.textDim
                font.family: Style.font
                font.pixelSize: Style.small
            }
        }
    }

    // One property: stopwatch, label, value(s), keyframe navigator, reset;
    // its keyframes on the lane.
    component PropertyRow: Item {
        id: propertyRow
        // The lane geometry it lays out with: the panel's, or for a block
        // its slot's, which stops following while the block is off screen.
        property real leftW: controls.leftWidth
        property real laneW: controls.laneWidth
        property var lanes: controls.laneView
        function laneX(frame) { return controls.laneXIn(lanes, frame, laneW) }
        property var row: ({})
        property int clipId
        // In a block being taken down: no "=" mark, which follows the
        // selection's modifiers.
        property bool leaving: false
        property int effectIndex
        property string effectType
        property bool locked: false
        readonly property var params: row.kind === "pair" ? row.params : row.param ? [row.param] : []
        readonly property bool animatable: params.length > 0 && params[0] && params[0].animatable
        readonly property bool animated: params.length > 0 && params[0] && params[0].animated
        // Values that moved with the playhead since the row was made
        // (EffectBlock.live): param key -> value, for the block's effect.
        property var live: null
        function valueOf(p) {
            if (p && p.animated && live) {
                const v = live[p.key]
                if (v !== undefined)
                    return v
            }
            return p ? p.value : 0
        }
        property var laneParams: []
        // Whether a key of this row is picked: only then do its key dots
        // look at the selection.
        readonly property bool hasPickedKeys: laneParams.some(p => p && Ui.hasSelectedKeys(clipId, effectIndex, p.key))
        onParamsChanged: {
            if (!params.some(p => p && p.keys && p.keys.length)) {
                if (laneParams.length)
                    laneParams = []
            } else if (!controls.sameKeys(params, laneParams)) {
                laneParams = params
            }
        }
        readonly property var keyFrames: {
            const frames = []
            if (!laneParams.length)
                return frames
            // A half-frame bucket contains at most one accepted key.
            // Check both neighbours too, preserving pair order and subframes.
            const seen = new Map()
            for (const p of laneParams) {
                if (!p)
                    continue
                for (const k of p.keys) {
                    const bucket = Math.floor(k.frame * 2)
                    if (seen.has(bucket) || Math.abs(seen.get(bucket - 1) - k.frame) < 0.5
                            || Math.abs(seen.get(bucket + 1) - k.frame) < 0.5)
                        continue
                    seen.set(bucket, k.frame)
                    frames.push({ frame: k.frame, interpolation: k.interpolation, rove: k.rove === true })
                }
            }
            return frames
        }
        // The keys' frames in order (a pair's two lists follow each other in
        // keyFrames), so a playhead step finds its place by halving.
        readonly property var keyTimes: keyFrames.map(k => k.frame).sort((a, b) => a - b)
        // How many keys are before `frame`.
        function keysBefore(frame) {
            let low = 0, high = keyTimes.length
            while (low < high) {
                const mid = (low + high) >> 1
                if (keyTimes[mid] < frame)
                    low = mid + 1
                else
                    high = mid
            }
            return low
        }
        readonly property bool onKey: {
            if (!animated || keyTimes.length === 0)
                return false
            const at = keysBefore(controls.playhead)
            return (at < keyTimes.length && keyTimes[at] - controls.playhead < 0.5) || (at > 0 && controls.playhead - keyTimes[at - 1] < 0.5)
        }
        readonly property string expandKey: clipId + ":" + effectIndex + ":" + params.map(p => p ? p.key : "").join(",")
        // Twirled open: the graphs when keyframed, otherwise a slider (one value).
        readonly property bool twirls: row.kind === "param" && params.length === 1 && !!params[0] && isFinite(params[0].min) && isFinite(params[0].max) && params[0].max > params[0].min
        readonly property bool open: (animated || twirls) && controls.expanded[expandKey] === true
        width: parent ? parent.width : 0
        height: 26
        // A hairline under every property, across the names and values, as
        // Premiere rules its Effect Controls (the lanes rule their own side).
        Rectangle { anchors.bottom: parent.bottom; width: propertyRow.leftW; height: 1; color: Style.line; opacity: 0.55 }

        // Twirl a property open: its graphs when keyframed, else a slider.
        IconButton { hostWindow: controls.hostWindow;
            x: 4
            anchors.verticalCenter: parent.verticalCenter
            width: 20
            visible: (propertyRow.animated && (propertyRow.row.kind === "param" || propertyRow.row.kind === "pair")) || propertyRow.twirls
            icon: propertyRow.open ? "chevronDown" : "chevronRight"
            iconSize: 13
            tint: Style.text
            tip: propertyRow.animated ? qsTr("Show the value and velocity graphs") : qsTr("Show the slider")
            onClicked: controls.toggleExpanded(propertyRow.expandKey)
        }

        // A pair (Position, Anchor Point, mask centre and size) is one undo
        // step, never X done and Y not.
        function setAll(animated) {
            timeline.beginGesture()
            for (const p of params)
                timeline.setAnimated(clipId, effectIndex, p.key, animated, program.position)
            timeline.endGesture()
        }
        // As Premiere: when any of them has no key here, add keys to those;
        // only when all have one, remove them all.
        function toggleKeyAll() {
            const here = p => (p.keys || []).some(k => Math.abs(k.frame - program.position) < 0.5)
            const present = params.filter(p => p)
            const missing = present.filter(p => !here(p))
            timeline.beginGesture()
            for (const p of (missing.length > 0 ? missing : present))
                timeline.toggleKey(clipId, effectIndex, p.key, program.position)
            timeline.endGesture()
        }
        function signedFrames(frames) { return (frames < 0 ? "-" : "+") + timeline.timecode(Math.abs(Math.round(frames))) }
        function resetAll() {
            timeline.beginGesture()
            for (const p of params)
                timeline.setParam(clipId, effectIndex, p.key, p.defaultValue, program.position)
            timeline.endGesture()
        }

        // Fixed columns: stopwatch, label, values, then the keyframe
        // navigator and reset pinned to the right edge of the left pane.
        IconButton { hostWindow: controls.hostWindow;
            x: 25
            anchors.verticalCenter: parent.verticalCenter
            width: 24
            opacity: propertyRow.animatable ? 1 : 0
            enabled: propertyRow.animatable && !propertyRow.locked
            icon: propertyRow.animated ? "stopwatchOn" : "stopwatch"
            iconSize: 17
            checked: propertyRow.animated
            tint: Style.text
            tip: qsTr("Toggle animation")
            // Turning it off deletes the keyframes: Premiere asks first.
            onClicked: {
                if (!propertyRow.animated || propertyRow.keyFrames.length === 0) {
                    propertyRow.setAll(!propertyRow.animated)
                    return
                }
                const row = propertyRow
                confirm.ask(qsTr("Delete keyframes?"), qsTr("This action will delete existing keyframes. Do you want to continue?"),
                            qsTr("OK"), () => row.setAll(false))
            }
        }
        // Expression, loop or wiggle on the property: "=" before the label
        // as in After Effects, red with the error in place of the values
        // when the expression fails.
        // Read from the panel's map, which changes only when a modifier
        // does: tied to the history, every row (200 on a heavy clip) ran
        // this and a C++ call on every edit.
        readonly property bool modded: {
            if (row.kind !== "param" && row.kind !== "pair" || leaving)
                return false
            const keys = controls.modifiedKeys[clipId + ":" + effectIndex]
            return !!keys && params.some(p => p && keys.includes(p.key))
        }
        readonly property string modError: {
            if (!modded)
                return ""
            const at = program.position + timeline.historyIndex * 0
            for (const p of params) {
                const e = p ? motionTools.modifiers(clipId, effectIndex, p.key, at).error : ""
                if (e)
                    return e
            }
            return ""
        }
        Text {
            objectName: "expressionMark"
            x: 52
            anchors.verticalCenter: parent.verticalCenter
            visible: propertyRow.modded
            text: "="
            color: propertyRow.modError ? Style.danger : Style.accentInk
            font.family: Style.font
            font.pixelSize: Style.body + 1
            font.weight: Font.DemiBold
        }
        MouseArea {
            x: 52
            width: 110
            height: parent.height
            visible: propertyRow.row.kind === "param" || propertyRow.row.kind === "pair"
            acceptedButtons: Qt.RightButton
            onClicked: modMenu.createObject(propertyRow).popup()
        }
        // Made when asked for: a menu in every row, built up front and kept
        // bound to the history, cost more than the rest of the row.
        Component {
            id: modMenu
            PMenu {
                onClosed: destroy()
                Repeater {
                    model: propertyRow.params
                    PMenuItem {
                        required property var modelData
                        objectName: "editExpression"
                        text: propertyRow.params.length > 1 ? qsTr("Edit Expression: %1").arg(modelData.label) : qsTr("Edit Expression...")
                        onTriggered: expressionDialog.edit(propertyRow.clipId, propertyRow.effectIndex, modelData.key, modelData.label)
                    }
                }
                PMenu {
                    title: qsTr("Loop Keyframes")
                    enabled: propertyRow.animated
                    Repeater {
                        model: [["", qsTr("Off")], ["cycle", qsTr("Cycle")], ["pingpong", qsTr("Ping-Pong")], ["continue", qsTr("Continue")]]
                        PMenuItem {
                            required property var modelData
                            text: modelData[1]
                            checkable: true
                            checked: (timeline.historyIndex, propertyRow.params.length > 0 && !!propertyRow.params[0]
                                      && (motionTools.modifiers(propertyRow.clipId, propertyRow.effectIndex, propertyRow.params[0].key, 0).loop || "") === modelData[0])
                            onTriggered: {
                                timeline.beginGesture()
                                for (const p of propertyRow.params)
                                    motionTools.setLoop(propertyRow.clipId, propertyRow.effectIndex, p.key, modelData[0])
                                timeline.endGesture()
                            }
                        }
                    }
                }
                PMenuItem {
                    text: qsTr("Remove Expression, Loop and Wiggle")
                    enabled: propertyRow.modded
                    onTriggered: {
                        timeline.beginGesture()
                        for (const p of propertyRow.params) {
                            motionTools.setExpression(propertyRow.clipId, propertyRow.effectIndex, p.key, "")
                            motionTools.setLoop(propertyRow.clipId, propertyRow.effectIndex, p.key, "")
                            motionTools.setWiggle(propertyRow.clipId, propertyRow.effectIndex, p.key, 0, 0)
                        }
                        timeline.endGesture()
                    }
                }
            }
        }
        Text {
            objectName: "expressionError"
            x: 164
            width: Math.max(40, propertyRow.leftW - 92 - 164 - 4)
            anchors.verticalCenter: parent.verticalCenter
            visible: propertyRow.modError !== ""
            text: propertyRow.modError
            color: Style.danger
            font.family: Style.font
            font.pixelSize: Style.small
            elide: Text.ElideRight
            MouseArea { id: errorHover; anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.NoButton }
            Loader { active: errorHover.containsMouse; sourceComponent: PTip { visible: errorHover.containsMouse; text: propertyRow.modError } }
        }
        // A mask's heading: twirl, name on a bar lit while it's picked, the
        // Inverted switch; right-click for its menu, double-click to rename.
        // Made only on mask heading rows.
        Loader {
            active: propertyRow.row.kind === "maskHeader"
            visible: active
            x: 22
            anchors.verticalCenter: parent.verticalCenter
            sourceComponent: Rectangle {
                id: maskHeading
                objectName: "maskHeader"
                readonly property int slot: propertyRow.row.slot || 1
                readonly property string key: controls.maskGroupKey(propertyRow.clipId, propertyRow.effectIndex, slot)
                readonly property bool shut: controls.collapsed[key] === true
                readonly property bool picked: Ui.maskClip === propertyRow.clipId && Ui.maskEffect === propertyRow.effectIndex && Ui.maskSlot === slot
                readonly property bool renaming: controls.renameMaskClip === propertyRow.clipId
                                                 && controls.renameMaskEffect === propertyRow.effectIndex && controls.renameMaskSlot === slot
                readonly property bool inverted: !!propertyRow.row.invert && propertyRow.row.invert.value >= 0.5
                width: Math.max(80, propertyRow.leftW - 64)
                height: 20
                radius: 4
                color: picked ? Style.gray(0.3) : headerHover.containsMouse ? Style.hover : Style.rowHeader
                Icon { hostWindow: controls.hostWindow;
                    id: maskTwirl
                    x: 4
                    anchors.verticalCenter: parent.verticalCenter
                    name: parent.shut ? "chevronRight" : "chevronDown"
                    size: 12
                    color: Style.textDim
                }
                Text {
                    x: 22
                    width: parent.width - 48
                    visible: !maskHeading.renaming
                    anchors.verticalCenter: parent.verticalCenter
                    text: propertyRow.row.label || ""
                    color: parent.picked ? Style.strong : Style.text
                    font.family: Style.font
                    font.pixelSize: Style.body + 1
                    elide: Text.ElideRight
                }
                MouseArea {
                    id: headerHover
                    objectName: "maskHeadingDrag"
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    // Dragged onto another effect's heading, the mask moves there.
                    preventStealing: true
                    drag.target: Ui.dragProxy
                    drag.threshold: 6
                    onPressed: (event) => { if (event.button === Qt.LeftButton) Ui.placeDragProxy(this, event.x, event.y) }
                    onPositionChanged: (event) => { if (pressed) Ui.followPointer(this, event.x, event.y) }
                    drag.onActiveChanged: {
                        if (drag.active) {
                            Ui.beginMediaDrag({ name: propertyRow.row.label || qsTr("Mask"), mask: true, fromClip: propertyRow.clipId,
                                                fromIndex: propertyRow.effectIndex, slot: maskHeading.slot }, ["a1edit/mask"])
                            Ui.followPointer(headerHover, headerHover.mouseX, headerHover.mouseY)
                        } else {
                            Ui.endMediaDrag()
                        }
                    }
                    onClicked: (event) => {
                        const header = parent
                        if (event.button === Qt.RightButton) {
                            controls.openMaskMenu(propertyRow.clipId, propertyRow.effectIndex, header.slot, header, event.x, event.y)
                            return
                        }
                        if (event.x < 20) {
                            const next = Object.assign({}, controls.collapsed)
                            next[header.key] = !header.shut
                            controls.collapsed = next
                            return
                        }
                        // Picks the mask: its outline and handles show in the
                        // Program Monitor; click again to let it go.
                        if (header.picked)
                            Ui.pickMask(0, -1)
                        else
                            Ui.pickMask(propertyRow.clipId, propertyRow.effectIndex, header.slot)
                    }
                    onDoubleClicked: (event) => {
                        if (event.x >= 20)
                            controls.renameMaskAt(propertyRow.clipId, propertyRow.effectIndex, parent.slot)
                    }
                }
                // Inverted, as the switch on Premiere's mask heading.
                IconButton { hostWindow: controls.hostWindow;
                    objectName: "maskInvertToggle"
                    anchors.right: parent.right
                    anchors.rightMargin: 2
                    anchors.verticalCenter: parent.verticalCenter
                    width: 18; height: 18
                    icon: "invert"
                    iconSize: 12
                    checked: maskHeading.inverted
                    tip: maskHeading.inverted ? qsTr("Inverted: the mask keeps what's outside it") : qsTr("Invert the mask")
                    onClicked: timeline.setParam(propertyRow.clipId, propertyRow.effectIndex, Ui.maskKey(maskHeading.slot, "Invert"),
                                                 maskHeading.inverted ? 0 : 1, program.position)
                }
                Loader {
                    active: maskHeading.renaming
                    x: 20
                    width: parent.width - 44
                    height: parent.height
                    sourceComponent: TextField {
                        objectName: "maskRenameField"
                        id: maskRenameInput
                        // The app's own context menu, not Qt's default (Ui.openTextMenu).
                        ContextMenu.menu: null
                        ContextMenu.onRequested: (position) => Ui.openTextMenu(maskRenameInput, position)
                        text: propertyRow.row.label || ""
                        font.family: Style.font
                        font.pixelSize: Style.body
                        color: Style.strong
                        padding: 2
                        selectByMouse: true
                        background: Rectangle { color: Style.field; border.color: Style.accent; radius: 3 }
                        Component.onCompleted: { forceActiveFocus(); selectAll() }
                        function finish(save) {
                            if (save)
                                timeline.renameMask(propertyRow.clipId, propertyRow.effectIndex, maskHeading.slot, text)
                            controls.renameMaskClip = 0
                            controls.renameMaskSlot = 0
                        }
                        onAccepted: finish(true)
                        onActiveFocusChanged: if (!activeFocus && maskHeading.renaming) finish(true)
                        Keys.onEscapePressed: finish(false)
                    }
                }
            }
        }
        Text {
            visible: propertyRow.row.kind !== "maskHeader"
            x: propertyRow.row.kind === "heading" ? 26 : propertyRow.modded ? 62 : 52
            anchors.verticalCenter: parent.verticalCenter
            width: propertyRow.row.kind === "heading" ? 240 : propertyRow.modded ? 98 : 108
            text: propertyRow.row.label || ""
            color: propertyRow.row.kind === "heading" ? Style.textDim : propertyRow.row.disabled ? Style.textFaint : Style.text
            font.family: Style.font
            font.pixelSize: propertyRow.row.kind === "heading" ? Style.small : Style.body + 1
            font.weight: propertyRow.row.kind === "heading" ? Font.DemiBold : Font.Normal
            font.capitalization: propertyRow.row.kind === "heading" ? Font.AllUppercase : Font.MixedCase
            elide: Text.ElideRight
        }
        Row {
            x: 164
            visible: propertyRow.modError === ""
            anchors.verticalCenter: parent.verticalCenter
            spacing: 14
            Repeater {
                model: propertyRow.row.kind === "param" || propertyRow.row.kind === "pair" ? propertyRow.params.length : 0
                HotNumber {
                    required property int index
                    readonly property var p: propertyRow.params[index]
                    readonly property real offset: propertyRow.row.offset ? propertyRow.row.offset[index] : 0
                    value: p ? propertyRow.valueOf(p) + offset : 0
                    resetValue: p && p.defaultValue !== undefined && !propertyRow.animated ? p.defaultValue + offset : NaN
                    from: p ? p.min + offset : 0
                    to: p ? p.max + offset : 0
                    step: p ? p.step : 1
                    decimals: p ? p.decimals : 1
                    suffix: p ? p.suffix : ""
                    enabled: !propertyRow.locked && !propertyRow.row.disabled
                    onEdited: (v) => timeline.setParam(propertyRow.clipId, propertyRow.effectIndex, p.key, v - offset, program.position)
                }
            }
            // Made only on mask tool rows: every property row had them hidden.
            Loader {
                active: propertyRow.row.kind === "maskTools"
                visible: active
                sourceComponent: Row {
                    spacing: 2
                    IconButton { hostWindow: controls.hostWindow;
                        objectName: "maskEllipse"
                        icon: "ellipse"
                        iconSize: 14
                        tip: qsTr("Create ellipse mask")
                        onClicked: controls.addMask(propertyRow.clipId, propertyRow.effectIndex, 1)
                    }
                    IconButton { hostWindow: controls.hostWindow;
                        objectName: "maskRectangle"
                        icon: "rectangle"
                        iconSize: 14
                        tip: qsTr("Create rectangle mask")
                        onClicked: controls.addMask(propertyRow.clipId, propertyRow.effectIndex, 2)
                    }
                    IconButton { hostWindow: controls.hostWindow;
                        objectName: "maskPolygon"
                        icon: "polygon"
                        iconSize: 14
                        tip: qsTr("Create 4-point polygon mask (drag its points in the Program Monitor)")
                        onClicked: controls.addMask(propertyRow.clipId, propertyRow.effectIndex, 3)
                    }
                    IconButton { hostWindow: controls.hostWindow;
                        objectName: "maskPen"
                        icon: "pen"
                        iconSize: 14
                        checked: Ui.maskDrawClip === propertyRow.clipId && Ui.maskEffect === propertyRow.effectIndex
                        tip: qsTr("Free draw Bezier: click points in the Program Monitor, then click the first one to close")
                        onClicked: {
                            if (Ui.maskDrawClip === propertyRow.clipId) {
                                Ui.maskDrawClip = 0
                                return
                            }
                            // The path goes into a new mask.
                            const slot = Ui.freeMaskSlot(timeline.masksOf(propertyRow.clipId, propertyRow.effectIndex))
                            if (slot === 0) {
                                Ui.toast(qsTr("This effect has %1 masks already.").arg(Ui.maxMasks))
                                return
                            }
                            Ui.pickMask(propertyRow.clipId, propertyRow.effectIndex, slot)
                            Ui.maskDrawClip = propertyRow.clipId
                        }
                    }
                    IconButton { hostWindow: controls.hostWindow;
                        objectName: "maskRemove"
                        readonly property var used: propertyRow.row.kind === "maskTools"
                                                    ? (timeline.historyIndex, timeline.masksOf(propertyRow.clipId, propertyRow.effectIndex)) : []
                        visible: used.length > 0
                        icon: "trash"
                        iconSize: 12
                        tip: qsTr("Remove mask")
                        // The picked mask, else the last one.
                        onClicked: {
                            const picked = Ui.maskClip === propertyRow.clipId && Ui.maskEffect === propertyRow.effectIndex && used.indexOf(Ui.maskSlot) >= 0
                            controls.deleteMask(propertyRow.clipId, propertyRow.effectIndex, picked ? Ui.maskSlot : used[used.length - 1])
                        }
                    }
                }
            }
            // Mask Path: track the mask back or forward a frame, or on to the
            // clip's edge, by the tracking method.
            // Made only on Mask Path rows (8 buttons, a menu and a C++ call per edit each).
            Loader {
                active: propertyRow.row.kind === "maskPath"
                visible: active
                sourceComponent: Row {
                    spacing: 2
                    IconButton { hostWindow: controls.hostWindow;
                        icon: "stepBack"; iconSize: 12; enabled: !timeline.maskTracking
                        tip: qsTr("Track selected mask backward one frame")
                        onClicked: timeline.trackMask(propertyRow.clipId, program.position, -1, false, trackOptions.method, propertyRow.effectIndex, propertyRow.row.slot || 1)
                    }
                    IconButton { hostWindow: controls.hostWindow;
                        icon: "playBack"; iconSize: 12; enabled: !timeline.maskTracking
                        tip: qsTr("Track selected mask backward")
                        onClicked: timeline.trackMask(propertyRow.clipId, program.position, -1, true, trackOptions.method, propertyRow.effectIndex, propertyRow.row.slot || 1)
                    }
                    IconButton { hostWindow: controls.hostWindow;
                        objectName: "maskTrackBoth"
                        icon: "playAround"; iconSize: 12; enabled: !timeline.maskTracking
                        tip: qsTr("Track selected mask bi-directionally")
                        onClicked: timeline.trackMask(propertyRow.clipId, program.position, 0, true, trackOptions.method, propertyRow.effectIndex, propertyRow.row.slot || 1)
                    }
                    IconButton { hostWindow: controls.hostWindow;
                        icon: "play"; iconSize: 12; enabled: !timeline.maskTracking
                        tip: qsTr("Track selected mask forward")
                        onClicked: timeline.trackMask(propertyRow.clipId, program.position, 1, true, trackOptions.method, propertyRow.effectIndex, propertyRow.row.slot || 1)
                    }
                    IconButton { hostWindow: controls.hostWindow;
                        icon: "stepForward"; iconSize: 12; enabled: !timeline.maskTracking
                        tip: qsTr("Track selected mask forward one frame")
                        onClicked: timeline.trackMask(propertyRow.clipId, program.position, 1, false, trackOptions.method, propertyRow.effectIndex, propertyRow.row.slot || 1)
                    }
                    // Frame or Clip: what moving the tracked mask in the Program
                    // Monitor changes (this frame's key, or all of them).
                    IconButton { hostWindow: controls.hostWindow;
                        objectName: "maskClipLevel"
                        icon: "film"; iconSize: 12
                        checked: Ui.maskClipLevel
                        tip: Ui.maskClipLevel ? qsTr("Clip-level adjustments: moving, scaling or turning the mask shifts every tracked key")
                                              : qsTr("Frame-level adjustments: moving the mask keys this frame only (click for clip-level)")
                        onClicked: Ui.maskClipLevel = !Ui.maskClipLevel
                    }
                    IconButton { hostWindow: controls.hostWindow;
                        visible: timeline.maskTracking
                        icon: "close"; iconSize: 10
                        tip: qsTr("Stop tracking (%1%)").arg(Math.round(timeline.maskTrackProgress * 100))
                        onClicked: timeline.cancelMaskTracking()
                    }
                    // The tracking method and Preview, in a wrench menu as
                    // Premiere has them: the row stays as narrow as its buttons,
                    // where a dropdown and a check box ran into the lanes.
                    IconButton { hostWindow: controls.hostWindow;
                        id: trackOptions
                        objectName: "maskTrackOptions"
                        icon: "wrench"; iconSize: 12
                        tip: qsTr("Tracking method")
                        // This mask's own method, else the last one picked.
                        readonly property int method: {
                            timeline.historyIndex
                            const own = timeline.maskTrackMethod(propertyRow.clipId, propertyRow.effectIndex, propertyRow.row.slot || 1)
                            return own >= 0 ? own : (prefs.maskTrackMethod || 0)
                        }
                        // The method as Position (1), Scale (2), Rotation (4) bits;
                        // masktrack::flagsOf / methodOf in C++.
                        readonly property int flags: method >= 8 ? (method & 7) : method === 2 ? 7 : method === 1 ? 3 : 1
                        function setFlags(f) {
                            if ((f & 7) === 0)
                                return
                            const m = f === 1 ? 0 : f === 3 ? 1 : f === 7 ? 2 : (8 | f)
                            timeline.setMaskTrackMethod(propertyRow.clipId, propertyRow.effectIndex, propertyRow.row.slot || 1, m)
                            prefs.set("maskTrackMethod", m)
                        }
                        // Made on first click: two of these (one per mask)
                        // were made with every clip selected that has masks.
                        onClicked: {
                            trackMenu.active = true
                            trackMenu.item.popup(trackOptions, 0, trackOptions.height)
                        }
                        Loader {
                            id: trackMenu
                            objectName: "maskTrackMenuLoader"
                            active: false
                            sourceComponent: PMenu {
                                objectName: "maskTrackMenu"
                                // Premiere 26: Position, Scale and Rotation tracked in
                                // any mix (at least one stays on).
                                Repeater {
                                    model: [qsTr("Position"), qsTr("Scale"), qsTr("Rotation")]
                                    PMenuItem {
                                        required property int index
                                        required property string modelData
                                        objectName: "maskTrack_" + modelData
                                        readonly property int bit: 1 << index
                                        text: modelData
                                        checkable: true
                                        checked: (trackOptions.flags & bit) !== 0
                                        enabled: !checked || trackOptions.flags !== bit
                                        onTriggered: trackOptions.setFlags(trackOptions.flags ^ bit)
                                    }
                                }
                                // #106: Perspective (4-Corner planar homography tracking).
                                PMenuItem {
                                    objectName: "maskTrack_Perspective"
                                    text: qsTr("Perspective (4-Corner)")
                                    checkable: true
                                    checked: trackOptions.method === 32
                                    onTriggered: {
                                        timeline.setMaskTrackMethod(propertyRow.clipId, propertyRow.effectIndex, propertyRow.row.slot || 1, 32)
                                        prefs.set("maskTrackMethod", 32)
                                    }
                                }
                                PMenuSeparator {}
                                // AI Shape (masktrack::kShape): MobileSAM finds the
                                // object again each frame and the mask takes its
                                // outline, not just a box moved along.
                                PMenuItem {
                                    objectName: "maskTrackShape"
                                    text: aiModels.isInstalled("sam") ? qsTr("AI Shape") : qsTr("AI Shape (download MobileSAM)")
                                    checkable: true
                                    checked: trackOptions.method === 16
                                    onTriggered: {
                                        if (!aiModels.isInstalled("sam")) {
                                            aiModels.install("sam")
                                            return
                                        }
                                        if (trackOptions.method === 16)
                                            trackOptions.setFlags(1)
                                        else {
                                            timeline.setMaskTrackMethod(propertyRow.clipId, propertyRow.effectIndex, propertyRow.row.slot || 1, 16)
                                            prefs.set("maskTrackMethod", 16)
                                        }
                                    }
                                }
                                PMenuSeparator {}
                                // Preview: the Program Monitor follows the mask as it tracks.
                                PMenuItem {
                                    objectName: "maskTrackPreview"
                                    text: qsTr("Preview")
                                    checkable: true
                                    checked: !!prefs.maskTrackPreview
                                    onTriggered: prefs.set("maskTrackPreview", !prefs.maskTrackPreview)
                                }
                            }
                        }
                    }
                    Connections {
                        target: propertyRow.row.kind === "maskPath" ? timeline : null
                        function onMaskTrackingChanged() {
                            if (prefs.maskTrackPreview && timeline.maskTrackFrame >= 0 && timeline.maskTrackProgress > 0)
                                program.seek(timeline.maskTrackFrame)
                        }
                    }
                }
            }
            // Made on the rows that use them: hidden on every other row, they
            // were a good part of making each one.
            Loader {
                active: propertyRow.row.kind === "check"
                visible: active
                sourceComponent: PCheckBox {
                    text: ""
                    checked: propertyRow.row.param ? propertyRow.row.param.value >= 0.5 : false
                    enabled: !propertyRow.locked
                    onToggled: timeline.setParam(propertyRow.clipId, propertyRow.effectIndex, propertyRow.row.param.key, checked ? 1 : 0, program.position)
                }
            }
            Loader {
                active: propertyRow.row.kind === "choice"
                visible: active
                sourceComponent: PComboBox {
                    // To the reset (or the keyframe navigator): "Normal" and
                    // "Subject (click)" whole at the narrowest pane, not "Nor…".
                    width: Math.min(180, propertyRow.leftW - 164 - (propertyRow.animated ? 96 : 36))
                    sections: propertyRow.row.param && propertyRow.row.param.key === "blend" ? [2, 7, 12, 19, 23] : []
                    model: propertyRow.row.param ? propertyRow.row.param.choices : []
                    currentIndex: propertyRow.row.param ? Math.round(propertyRow.row.param.value) : 0
                    enabled: !propertyRow.locked
                    onActivated: (index) => timeline.setParam(propertyRow.clipId, propertyRow.effectIndex, propertyRow.row.param.key, index, program.position)
                }
            }
        }
        // Mask Path keyframes: its stopwatch, navigator and keys in the
        // lane (each key a whole path). Made only on Mask Path rows; the
        // keys are read again only when the history moves.
        Loader {
            active: propertyRow.row.kind === "maskPath"
            visible: active
            width: parent.width
            height: parent.height
            z: 2 // over the row's own (empty) lane, which takes presses for its marquee
            sourceComponent: Item {
                id: pathKeys
                readonly property int slot: propertyRow.row.slot || 1
                readonly property var frames: { timeline.historyIndex; return timeline.maskPathKeys(propertyRow.clipId, propertyRow.effectIndex, slot) }
                readonly property bool animated: frames.length > 0
                readonly property bool onKey: frames.some(f => Math.abs(f - controls.playhead) < 0.5)
                property int picked: -1     // the key picked in the lane (its index)
                property real dragFrames: 0 // while one is dragged
                IconButton { hostWindow: controls.hostWindow;
                    objectName: "maskPathStopwatch"
                    x: 25
                    anchors.verticalCenter: parent.verticalCenter
                    width: 24
                    enabled: !propertyRow.locked
                    icon: pathKeys.animated ? "stopwatchOn" : "stopwatch"
                    iconSize: 17
                    checked: pathKeys.animated
                    tint: Style.text
                    tip: qsTr("Toggle animation of the mask path")
                    onClicked: {
                        const set = (on) => timeline.setMaskPathAnimated(propertyRow.clipId, program.position, on, propertyRow.effectIndex, pathKeys.slot)
                        if (!pathKeys.animated || pathKeys.frames.length <= 1) {
                            set(!pathKeys.animated)
                            return
                        }
                        confirm.ask(qsTr("Delete keyframes?"), qsTr("This action will delete existing keyframes. Do you want to continue?"),
                                    qsTr("OK"), () => set(false))
                    }
                }
                Row {
                    objectName: "maskPathKeyNavigator"
                    x: propertyRow.leftW - 92
                    anchors.verticalCenter: parent.verticalCenter
                    visible: pathKeys.animated
                    NavButton {
                        iconSize: 17
                        icon: "kfPrev"
                        enabled: pathKeys.frames.some(f => f < controls.playhead - 0.5)
                        ink: enabled ? Style.keyInk : Style.keyInkOff
                        tip: qsTr("Go to Previous Keyframe")
                        onClicked: { const f = pathKeys.frames.filter(f => f < program.position - 0.5); if (f.length) program.seek(Math.max(...f)) }
                    }
                    NavButton {
                        objectName: "maskPathAddKey"
                        icon: pathKeys.onKey ? "kfLinear" : "keyframeOutline"
                        iconSize: 13
                        enabled: !propertyRow.locked
                        ink: pathKeys.onKey ? Style.accentInk : Style.keyInk
                        tip: qsTr("Add/Remove Keyframe")
                        onClicked: timeline.toggleMaskPathKey(propertyRow.clipId, program.position, propertyRow.effectIndex, pathKeys.slot)
                    }
                    NavButton {
                        iconSize: 17
                        icon: "kfNext"
                        enabled: pathKeys.frames.some(f => f > controls.playhead + 0.5)
                        ink: enabled ? Style.keyInk : Style.keyInkOff
                        tip: qsTr("Go to Next Keyframe")
                        onClicked: { const f = pathKeys.frames.filter(f => f > program.position + 0.5); if (f.length) program.seek(Math.min(...f)) }
                    }
                }
                // The keys: a tracked mask has one on every frame, so they
                // are drawn as one strip of ticks past 200 rather than an
                // item each.
                Item {
                    x: propertyRow.leftW
                    width: propertyRow.laneW
                    height: parent.height
                    clip: true
                    visible: controls.lanesShown && pathKeys.animated
                    Canvas {
                        anchors.fill: parent
                        visible: pathKeys.frames.length > 200
                        renderStrategy: Canvas.Cooperative
                        // Painted again when the keys or the lane's view change.
                        readonly property var view: visible ? [pathKeys.frames, propertyRow.lanes, propertyRow.laneW] : []
                        onViewChanged: if (visible) requestPaint()
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.reset()
                            ctx.fillStyle = Style.gray(0.86)
                            let last = -1
                            for (const f of pathKeys.frames) {
                                const x = Math.round(propertyRow.laneX(f))
                                if (x === last || x < 0 || x > width)
                                    continue
                                ctx.fillRect(x, height / 2 - 4, 1, 8)
                                last = x
                            }
                        }
                    }
                    Repeater {
                        model: pathKeys.frames.length <= 200 ? pathKeys.frames.length : 0
                        Item {
                            id: pathKey
                            objectName: "maskPathKey"
                            required property int index
                            readonly property real frame: pathKeys.frames[index] !== undefined ? pathKeys.frames[index] : 0
                            readonly property bool picked: pathKeys.picked === index
                            readonly property real shownFrame: frame + (picked ? pathKeys.dragFrames : 0)
                            x: propertyRow.laneX(shownFrame) - width / 2
                            width: 18
                            height: parent.height
                            Icon { hostWindow: controls.hostWindow; anchors.centerIn: parent; name: "kfLinearEdge"; size: 19; color: Style.keyEdge }
                            Icon { hostWindow: controls.hostWindow;
                                anchors.centerIn: parent
                                name: "kfLinear"
                                size: pathKeyMouse.containsMouse ? 20 : 19
                                color: pathKey.picked ? Style.accent : pathKeyMouse.containsMouse ? Style.keyHover : Style.gray(0.86)
                            }
                            MouseArea {
                                id: pathKeyMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                preventStealing: true
                                acceptedButtons: Qt.LeftButton | Qt.RightButton
                                cursorShape: pressed ? Qt.SizeHorCursor : Qt.PointingHandCursor
                                property real pressFrame
                                onPressed: (event) => {
                                    pathKeys.picked = pathKey.index
                                    pathKeys.dragFrames = 0
                                    pressFrame = controls.frameAtLane(mapToItem(pathKey.parent, event.x, 0).x)
                                    if (event.button === Qt.RightButton)
                                        pathKeyMenu.createObject(pathKey, { frame: pathKey.frame }).popup()
                                }
                                onPositionChanged: (event) => {
                                    if (!pressed || (pressedButtons & Qt.RightButton))
                                        return
                                    const at = controls.frameAtLane(mapToItem(pathKey.parent, event.x, 0).x)
                                    const landed = Math.round(controls.snapKeyFrame(pathKey.frame + at - pressFrame, (event.modifiers & Qt.ShiftModifier) !== 0))
                                    pathKeys.dragFrames = landed - pathKey.frame
                                    if (pathKeys.dragFrames !== 0)
                                        controls.showKeyHint(timeline.timecode(landed), pathKey, pathKey.width / 2)
                                }
                                onReleased: {
                                    const delta = pathKeys.dragFrames
                                    pathKeys.dragFrames = 0
                                    controls.keyHint = ""
                                    if (delta !== 0)
                                        timeline.moveMaskPathKey(propertyRow.clipId, pathKey.frame, pathKey.frame + delta, propertyRow.effectIndex, pathKeys.slot)
                                }
                                onCanceled: { pathKeys.dragFrames = 0; controls.keyHint = "" }
                                onDoubleClicked: program.seek(Math.round(pathKey.frame))
                            }
                        }
                    }
                    Component {
                        id: pathKeyMenu
                        PMenu {
                            id: pathMenu
                            property real frame
                            onClosed: destroy()
                            PMenuItem { text: qsTr("Go to Keyframe"); onTriggered: program.seek(Math.round(pathMenu.frame)) }
                            PMenuItem {
                                text: qsTr("Delete Keyframe")
                                onTriggered: timeline.toggleMaskPathKey(propertyRow.clipId, Math.round(pathMenu.frame), propertyRow.effectIndex, pathKeys.slot)
                            }
                        }
                    }
                }
            }
        }
        // Premiere's keyframe navigator: previous, add/remove (blue on a
        // keyframe), next; the arrows dim when there's no key that way.
        // Made while the property is keyframed.
        Loader {
            x: propertyRow.leftW - 92
            anchors.verticalCenter: parent.verticalCenter
            active: propertyRow.animated
            visible: active
            sourceComponent: keyNavigator
        }
        Component {
            id: keyNavigator
        Row {
            objectName: "ecKeyNavigator"
            spacing: 0
            readonly property bool hasPrev: propertyRow.animated && propertyRow.keyTimes.length > 0 && propertyRow.keyTimes[0] < controls.playhead - 0.5
            readonly property bool hasNext: propertyRow.animated && propertyRow.keyTimes.length > 0 && propertyRow.keyTimes[propertyRow.keyTimes.length - 1] > controls.playhead + 0.5
            NavButton {
                iconSize: 17
                icon: "kfPrev"
                enabled: parent.hasPrev
                ink: enabled ? Style.keyInk : Style.keyInkOff
                tip: qsTr("Go to Previous Keyframe")
                // This property's own keys (timeline.nextKey looked at every
                // property of the clip, so the arrow landed on others').
                onClicked: { const f = propertyRow.keyFrames.map(k => k.frame).filter(f => f < program.position - 0.5); if (f.length) program.seek(Math.max(...f)) }
            }
            NavButton {
                objectName: "ecAddKey"
                icon: propertyRow.onKey ? "kfLinear" : "keyframeOutline"
                iconSize: 13
                enabled: !propertyRow.locked
                ink: propertyRow.onKey ? Style.accentInk : Style.keyInk
                tip: qsTr("Add/Remove Keyframe")
                onClicked: propertyRow.toggleKeyAll()
            }
            NavButton {
                iconSize: 17
                icon: "kfNext"
                enabled: parent.hasNext
                ink: enabled ? Style.keyInk : Style.keyInkOff
                tip: qsTr("Go to Next Keyframe")
                onClicked: { const f = propertyRow.keyFrames.map(k => k.frame).filter(f => f > program.position + 0.5); if (f.length) program.seek(Math.min(...f)) }
            }
        }
        }
        IconButton { hostWindow: controls.hostWindow;
            x: propertyRow.leftW - 30
            anchors.verticalCenter: parent.verticalCenter
            width: 26
            visible: propertyRow.row.kind !== "maskTools" && propertyRow.row.kind !== "maskPath" && propertyRow.row.kind !== "heading" && propertyRow.row.kind !== "maskHeader"
            icon: "resetArrow"
            iconSize: 14
            tint: Style.textFaint
            tip: qsTr("Reset Parameter")
            enabled: !propertyRow.locked
            onClicked: propertyRow.resetAll()
        }

        // The lane: keyframes as diamonds (linear), circles (Bezier),
        // half shapes (ease) or squares (hold); drag to move, right-click
        // to change interpolation.
        Item {
            id: lane
            x: propertyRow.leftW
            width: propertyRow.laneW
            height: parent.height
            clip: true
            // A hairline between rows, as Premiere draws its lanes.
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.gray(0.1) }
            // Empty lane: click deselects keyframes, drag draws a marquee
            // that can span rows; Shift or Ctrl adds to the selection.
            MarqueeArea { anchors.fill: parent }
            // Keyed by count, as the heading's dots.
            Repeater {
                model: CountModel { size: propertyRow.keyFrames.length }
                Item {
                    id: keyItem
                    objectName: "ecKey"
                    required property int index
                    readonly property var modelData: propertyRow.keyFrames[index] || ({ frame: 0, interpolation: 0, rove: false })
                    readonly property bool picked: propertyRow.hasPickedKeys && (Ui.selectedKeys, propertyRow.laneParams.some(p => p && Ui.isKeySelected(propertyRow.clipId, propertyRow.effectIndex, p.key, modelData.frame)))
                    // This keyframe as selection entries, one per parameter keyed here.
                    function entries() {
                        const list = []
                        for (const p of propertyRow.params) {
                            const k = p ? p.keys.find(k => Math.abs(k.frame - modelData.frame) < 0.5) : null
                            if (k)
                                list.push({ clipId: propertyRow.clipId, index: propertyRow.effectIndex, type: propertyRow.effectType,
                                            key: p.key, frame: k.frame, value: k.value, interpolation: k.interpolation })
                        }
                        return list
                    }
                    readonly property real shownFrame: modelData.frame + (picked && controls.keyDragging ? controls.keyDrag : 0)
                    x: propertyRow.laneX(shownFrame) - width / 2
                    width: 18
                    height: propertyRow.height
                    z: picked ? 2 : 1
                    Connections {
                        target: controls
                        function onKeyMarqueeCommitted(area) {
                            const c = keyItem.mapToItem(controls, keyItem.width / 2, keyItem.height / 2)
                            if (c.x >= area.x && c.x <= area.x + area.width && c.y >= area.y && c.y <= area.y + area.height)
                                controls.marqueePicks = controls.marqueePicks.concat(keyItem.entries())
                        }
                    }
                    // Premiere's shapes: a diamond for Linear, an hourglass for
                    // Bezier, Continuous Bezier and the eases, a circle for Auto
                    // Bezier, a half diamond and block for Hold. Blue when picked.
                    readonly property string shape: keyItem.modelData.rove ? "kfRove" : ["kfLinear", "kfHold", "kfBezier", "kfBezier", "kfBezier", "kfAuto", "kfBezier"][keyItem.modelData.interpolation] || "kfLinear"
                    Icon { hostWindow: controls.hostWindow;
                        anchors.centerIn: parent
                        name: keyItem.shape + "Edge"
                        size: keyMouse.containsMouse || keyMouse.pressed ? 20 : 19
                        color: Style.keyEdge
                    }
                    Icon { hostWindow: controls.hostWindow;
                        anchors.centerIn: parent
                        name: keyItem.shape
                        size: keyMouse.containsMouse || keyMouse.pressed ? 20 : 19
                        color: keyItem.picked ? Style.accent : keyMouse.containsMouse ? Style.keyHover : Style.gray(0.86)
                    }
                    MouseArea {
                        id: keyMouse
                        anchors.fill: parent
                        anchors.topMargin: -2
                        anchors.bottomMargin: -2
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        preventStealing: true
                        hoverEnabled: true
                        cursorShape: pressed ? Qt.SizeHorCursor : Qt.PointingHandCursor
                        property real pressFrame
                        property bool toggled
                        onPressed: (event) => {
                            pressFrame = controls.frameAtLane(mapToItem(lane, event.x, 0).x)
                            toggled = false
                            Ui.activePanel = "effectControls"
                            // Ctrl-click flips the key between Linear and Auto Bezier.
                            if ((event.modifiers & Qt.ControlModifier) && !(event.modifiers & Qt.ShiftModifier) && event.button === Qt.LeftButton) {
                                toggled = true
                                timeline.toggleKeyLinear(propertyRow.clipId, propertyRow.effectIndex, propertyRow.params.map(p => p.key), keyItem.modelData.frame)
                                return
                            }
                            // Click picks this keyframe; Shift adds or removes it.
                            if (event.modifiers & Qt.ShiftModifier) {
                                toggled = true
                                Ui.selectedKeys = keyItem.picked
                                    ? Ui.selectedKeys.filter(k => !keyItem.entries().some(e => e.clipId === k.clipId && e.index === k.index && e.key === k.key && Math.abs(e.frame - k.frame) < 0.5))
                                    : Ui.selectedKeys.concat(keyItem.entries())
                            } else if (!keyItem.picked) {
                                Ui.selectedKeys = keyItem.entries()
                            }
                            if (event.button === Qt.RightButton) {
                                keyMenu.createObject(lane, { frame: keyItem.modelData.frame }).popup()
                            }
                        }
                        onPositionChanged: (event) => {
                            if (!pressed || (pressedButtons & Qt.RightButton) || !keyItem.picked)
                                return
                            const at = controls.frameAtLane(mapToItem(lane, event.x, 0).x)
                            if (!controls.keyDragging && Math.abs(at - pressFrame) < 1)
                                return
                            // The grabbed key snaps to the playhead; the rest follow by the same amount.
                            const landed = controls.snapKeyFrame(keyItem.modelData.frame + at - pressFrame, (event.modifiers & Qt.ShiftModifier) !== 0)
                            controls.keyDrag = landed - keyItem.modelData.frame
                            controls.keyDragging = true
                            controls.showKeyHint(timeline.timecode(Math.round(landed)) + "   " + propertyRow.signedFrames(controls.keyDrag),
                                                 keyItem, keyItem.width / 2)
                        }
                        onReleased: controls.finishKeyDrag()
                        onCanceled: { controls.keyDrag = 0; controls.keyDragging = false; controls.keyHint = "" }
                        onDoubleClicked: program.seek(Math.round(keyItem.modelData.frame))
                    }
                }
            }
            // Made on right-click, as the expression menu above.
            Component {
                id: keyMenu
                PMenu {
                id: menu
                onClosed: destroy()
                    property real frame
                    // Premiere's keyframe menu acts on every selected keyframe
                    // (the clicked one is always among them).
                    readonly property var targets: Ui.selectedKeys.length > 0 ? Ui.selectedKeys
                        : propertyRow.params.map(p => ({ clipId: propertyRow.clipId, index: propertyRow.effectIndex, key: p.key, frame: menu.frame }))
                    // Every picked key as one undo step, as setSpatial is.
                    function set(kind) {
                        timeline.beginGesture()
                        for (const k of targets)
                            timeline.setKeyInterpolation(k.clipId, k.index, k.key, k.frame, kind)
                        timeline.endGesture()
                    }
                    readonly property var current: {
                        const p = propertyRow.params[0]
                        const k = p ? p.keys.find(k => Math.abs(k.frame - menu.frame) < 0.5) : null
                        return k || ({ interpolation: -1, spatial: -1, rove: false })
                    }
                    // Both halves of the pair (and every picked key) as one step.
                    function setSpatial(kind) {
                        timeline.beginGesture()
                        for (const k of targets)
                            timeline.setKeySpatial(k.clipId, k.index, k.key, k.frame, kind)
                        timeline.endGesture()
                    }
                    PMenuItem { command: "edit.undo" }
                    PMenuSeparator {}
                    PMenuItem { text: qsTr("Cut"); shortcut: keymap.shortcutText("edit.cut"); onTriggered: { Ui.activePanel = "effectControls"; Ui.run("edit.copy"); Ui.run("edit.clear") } }
                    PMenuItem { text: qsTr("Copy"); shortcut: keymap.shortcutText("edit.copy"); onTriggered: { Ui.activePanel = "effectControls"; Ui.run("edit.copy") } }
                    PMenuItem { text: qsTr("Paste"); shortcut: keymap.shortcutText("edit.paste"); enabled: Ui.keyClipboard.length > 0; onTriggered: { Ui.activePanel = "effectControls"; Ui.run("edit.paste") } }
                    // Copy keyframes relative: the move starts from where this
                    // clip's properties stand now.
                    PMenuItem {
                        objectName: "pasteKeysRelative"
                        text: qsTr("Paste Relative")
                        enabled: Ui.keyClipboard.length > 0
                        onTriggered: timeline.pasteKeys(propertyRow.clipId, motionTools.relativeKeys(propertyRow.clipId, Ui.keyClipboard, program.position), program.position)
                    }
                    PMenuItem { text: qsTr("Clear"); shortcut: keymap.shortcutText("edit.clear"); onTriggered: { Ui.activePanel = "effectControls"; Ui.run("edit.clear") } }
                    PMenuSeparator {}
                    PMenuItem { text: qsTr("Select All"); shortcut: keymap.shortcutText("edit.selectAll"); onTriggered: Ui.selectedKeys = controls.allKeyEntries(propertyRow.clipId) }
                    PMenuSeparator {}
                    // Temporal interpolation: how the value changes in time.
                    PMenu {
                        title: qsTr("Temporal Interpolation")
                        PMenuItem { text: qsTr("Linear"); checkable: true; checked: menu.current.interpolation === 0; onTriggered: menu.set(0) }
                        PMenuItem { text: qsTr("Bezier"); checkable: true; checked: menu.current.interpolation === 2; onTriggered: menu.set(2) }
                        PMenuItem { text: qsTr("Auto Bezier"); checkable: true; checked: menu.current.interpolation === 5; onTriggered: menu.set(5) }
                        PMenuItem { text: qsTr("Continuous Bezier"); checkable: true; checked: menu.current.interpolation === 6; onTriggered: menu.set(6) }
                        PMenuItem { text: qsTr("Hold"); checkable: true; checked: menu.current.interpolation === 1; onTriggered: menu.set(1) }
                        PMenuSeparator {}
                        PMenuItem { text: qsTr("Ease In"); checkable: true; checked: menu.current.interpolation === 3; onTriggered: menu.set(3) }
                        PMenuItem { text: qsTr("Ease Out"); checkable: true; checked: menu.current.interpolation === 4; onTriggered: menu.set(4) }
                    }
                    // Rove Across Time: the key's time follows from the keys
                    // around it, for an even speed (not the first or last key).
                    PMenuItem {
                        objectName: "roveAcrossTime"
                        text: qsTr("Rove Across Time")
                        checkable: true
                        checked: menu.current.rove === true
                        enabled: {
                            const p = propertyRow.params[0]
                            if (!p || p.keys.length < 3)
                                return false
                            const i = p.keys.findIndex(k => Math.abs(k.frame - menu.frame) < 0.5)
                            return i > 0 && i < p.keys.length - 1
                        }
                        onTriggered: timeline.setKeyRove(propertyRow.clipId, propertyRow.effectIndex, propertyRow.params.filter(p => !!p).map(p => p.key), menu.frame, !(menu.current.rove === true))
                    }
                    // Spatial interpolation: the shape of the motion path, for
                    // Position-like pairs.
                    PMenu {
                        title: qsTr("Spatial Interpolation")
                        enabled: propertyRow.row.kind === "pair"
                        PMenuItem { text: qsTr("Linear"); checkable: true; checked: menu.current.spatial === 0; onTriggered: menu.setSpatial(0) }
                        // Bezier: the motion path's handles at this key, set by hand.
                        PMenuItem { objectName: "spatialBezier"; text: qsTr("Bezier"); checkable: true; checked: menu.current.spatial === 3; onTriggered: menu.setSpatial(3) }
                        PMenuItem { text: qsTr("Auto Bezier"); checkable: true; checked: menu.current.spatial === 1; onTriggered: menu.setSpatial(1) }
                        PMenuItem { text: qsTr("Continuous Bezier"); checkable: true; checked: menu.current.spatial === 2; onTriggered: menu.setSpatial(2) }
                    }
                    // Curve library: an ease on the stretch to the next key,
                    // in one click (motiontools.cpp, curves.cpp).
                    PMenu {
                        title: qsTr("Curve Library")
                        Repeater {
                            model: (motionTools.curvesRevision, motionTools.curvePresets())
                            PMenuItem {
                                required property var modelData
                                objectName: "curve_" + modelData.id
                                text: modelData.name
                                onTriggered: motionTools.applyCurve(menu.targets, modelData.id)
                            }
                        }
                        PMenuSeparator {}
                        PMenuItem {
                            text: qsTr("Save Curve as Preset...")
                            onTriggered: {
                                const t = menu.targets[0]
                                prompt.ask(qsTr("Curve Preset Name"), qsTr("My Curve"), (name) => {
                                    if (!motionTools.saveCurve(t.clipId, t.index, t.key, t.frame, name))
                                        Ui.toast(qsTr("Pick a keyframe with a change to the next one to save its curve."))
                                })
                            }
                        }
                    }
                    PMenu {
                        title: qsTr("Keyframe Assistant")
                        PMenuItem { text: qsTr("Time-Reverse Keyframes"); onTriggered: motionTools.reverseKeys(menu.targets) }
                        PMenuItem { text: qsTr("Convert to Hold"); onTriggered: motionTools.holdKeys(menu.targets) }
                        PMenuItem {
                            text: qsTr("Stagger Selected Clips...")
                            enabled: timeline.selection.length > 1
                            onTriggered: prompt.ask(qsTr("Stagger Keyframes (frames between clips)"), "5", (text) => motionTools.staggerKeys(timeline.selection, parseFloat(text) || 0))
                        }
                    }
                }
            }
        }
    }

    Component {
        id: textEditor
        // A text layer's words. They reach the picture as you type (in
        // 120 ms batches, one undo step for the whole typing); it used to
        // wait for the field to lose focus, so typing showed nothing. It
        // grows with its lines, scrolling past about eight.
        ScrollView {
            id: textRoot
            objectName: "ecTextField"
            property var entry
            property int clipId
            property int effectIndex
            readonly property real lineHeight: area.font.pixelSize * 1.35
            implicitHeight: Math.min(area.contentHeight + area.topPadding + area.bottomPadding, lineHeight * 8 + 12)
            clip: true
            // Prevent ScrollView's internal Flickable from stealing mouse drags when selecting text (#77).
            Component.onCompleted: if (contentItem && contentItem.interactive !== undefined) contentItem.interactive = false
            TextArea {
                id: area
                // The app's own context menu, not Qt's default (Ui.openTextMenu).
                ContextMenu.menu: null
                ContextMenu.onRequested: (position) => Ui.openTextMenu(area, position)
                property string sent: ""
                property bool typing: false
                text: textRoot.entry ? textRoot.entry.value : ""
                color: Style.text
                font.pixelSize: Style.body
                wrapMode: TextArea.Wrap
                selectByMouse: true
                persistentSelection: true
                placeholderText: qsTr("Type the text here")
                placeholderTextColor: Style.textFaint
                background: Rectangle { color: Style.field; border.color: area.activeFocus ? Style.focus : Style.fieldBorder; radius: Style.radius }
                function send() {
                    if (!textRoot.entry || text === sent)
                        return
                    sent = text
                    timeline.setString(textRoot.clipId, textRoot.effectIndex, textRoot.entry.key || "text", text)
                }
                function finish() {
                    live.stop()
                    send()
                    if (typing) {
                        typing = false
                        timeline.endGesture()
                    }
                }
                Component.onCompleted: sent = text
                onTextChanged: {
                    if (!activeFocus || text === sent)
                        return
                    if (!typing) {
                        typing = true
                        timeline.beginGesture()
                    }
                    live.restart()
                }
                onActiveFocusChanged: if (!activeFocus) finish()
                Component.onDestruction: if (typing) { typing = false; timeline.endGesture() }
                // Enter makes a new line, as in Premiere's text box; Shift+Enter
                // or Escape is done.
                Keys.onReturnPressed: (event) => { if (event.modifiers & Qt.ShiftModifier) area.focus = false; else event.accepted = false }
                Keys.onEscapePressed: focus = false
                // Typing wins over the app's one-key shortcuts (H, I, ...),
                // which otherwise ran tools instead of typing letters.
                Keys.onShortcutOverride: (event) => {
                    const mods = event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)
                    if ((event.text.length > 0 && !mods) || event.key === Qt.Key_Escape || event.key === Qt.Key_Return
                            || event.key === Qt.Key_Enter || event.key === Qt.Key_Backspace || event.key === Qt.Key_Delete)
                        event.accepted = true
                }
                Timer { id: live; interval: 120; onTriggered: area.send() }
            }
        }
    }
    // A graphic's gradient (Premiere 25's gradient editor): a bar with its
    // stops; click a stop to pick it, drag to move it, click the bar to add
    // one, and set the picked stop's color, opacity and location below.
    Component {
        id: gradientEditor
        Column {
            id: gradRoot
            objectName: "ecGradient"
            property var entry
            property int clipId
            property int effectIndex
            spacing: 4
            // The layer's Fill and Gradient End colors start it off.
            // Through the panel's refreshed clip, so a Fill change shows
            // (timeline.clip() alone is read once).
            readonly property var fx: ((controls.videoClip && controls.videoClip.id === clipId ? controls.videoClip
                                        : (timeline.historyIndex, timeline.clip(clipId))).effects || [])[effectIndex] || ({})
            function str(key, fallback) { const s = (fx.strings || []).find(s => s.key === key); return s ? s.value : fallback }
            function argb(c) {
                const q = Qt.color(c), h = (v) => ("0" + Math.round(v * 255).toString(16)).slice(-2)
                return "#" + h(q.a) + h(q.r) + h(q.g) + h(q.b)
            }
            function parse(text) {
                const out = []
                for (const part of (text || "").split(";")) {
                    const i = part.indexOf(":")
                    if (i > 0 && !isNaN(parseFloat(part.slice(0, i))))
                        out.push({ at: Math.max(0, Math.min(1, parseFloat(part.slice(0, i)))), color: part.slice(i + 1).trim() })
                }
                if (out.length < 2)
                    return [{ at: 0, color: argb(str("color", "#ffffff")) }, { at: 1, color: argb(str("color2", "#000000")) }]
                return out.sort((a, b) => a.at - b.at)
            }
            property var stops: parse(entry ? entry.value : "")
            onEntryChanged: stops = parse(entry ? entry.value : "")
            property int picked: 0
            function commit(list) {
                const sorted = list.slice().sort((a, b) => a.at - b.at)
                timeline.setString(clipId, effectIndex, "gradientStops", sorted.map(s => (Math.round(s.at * 1000) / 1000) + ":" + s.color).join(";"))
            }
            function change(i, what) {
                const list = stops.map(s => Object.assign({}, s))
                Object.assign(list[i], what)
                commit(list)
            }
            function addAt(at) {
                // The color the bar already has there.
                let a = stops[0], b = stops[stops.length - 1]
                for (let i = 0; i + 1 < stops.length; ++i)
                    if (at >= stops[i].at && at <= stops[i + 1].at) { a = stops[i]; b = stops[i + 1] }
                const t = b.at > a.at ? (at - a.at) / (b.at - a.at) : 0
                const ca = Qt.color(a.color), cb = Qt.color(b.color)
                const color = argb(Qt.rgba(ca.r + (cb.r - ca.r) * t, ca.g + (cb.g - ca.g) * t, ca.b + (cb.b - ca.b) * t, ca.a + (cb.a - ca.a) * t))
                const list = stops.concat([{ at: at, color: color }]).sort((x, y) => x.at - y.at)
                picked = list.findIndex(s => s.at === at && s.color === color)
                commit(list)
            }
            Item {
                width: parent.width
                height: 26
                Canvas {
                    id: bar
                    objectName: "ecGradientBar"
                    width: parent.width
                    height: 14
                    onWidthChanged: requestPaint()
                    Connections { target: gradRoot; function onStopsChanged() { bar.requestPaint() } }
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.clearRect(0, 0, width, height)
                        // A checkerboard under it, so opacity shows.
                        for (let x = 0; x < width; x += 7)
                            for (let y = 0; y < height; y += 7) {
                                ctx.fillStyle = ((x + y) / 7) % 2 ? "#9a9a9a" : "#d0d0d0"
                                ctx.fillRect(x, y, 7, 7)
                            }
                        const g = ctx.createLinearGradient(0, 0, width, 0)
                        for (const s of gradRoot.stops)
                            g.addColorStop(s.at, Qt.color(s.color))
                        ctx.fillStyle = g
                        ctx.fillRect(0, 0, width, height)
                    }
                    MouseArea { anchors.fill: parent; onClicked: (mouse) => gradRoot.addAt(Math.max(0, Math.min(1, mouse.x / width))) }
                }
                Repeater {
                    model: gradRoot.stops.length
                    Rectangle {
                        id: stopMark
                        required property int index
                        objectName: "ecGradientStop" + index
                        readonly property var stop: gradRoot.stops[index] || ({ at: 0, color: "#ffffffff" })
                        // While dragged it follows dragAt; the binding to the
                        // stop's place stays, so edits, undo and resizes show.
                        property real dragAt: -1
                        x: (dragAt >= 0 ? dragAt : stop.at) * bar.width - width / 2
                        y: 14
                        width: 10
                        height: 12
                        radius: 2
                        color: Qt.color(stop.color)
                        border.width: gradRoot.picked === index ? 2 : 1
                        border.color: gradRoot.picked === index ? Style.accent : Style.textFaint
                        MouseArea {
                            // 16 px to grab round the 10x12 mark; Delete removes the picked stop.
                            anchors.fill: parent
                            anchors.margins: -3
                            focus: gradRoot.picked === stopMark.index
                            Keys.onDeletePressed: if (gradRoot.stops.length > 2) { const list = gradRoot.stops.filter((s, i) => i !== stopMark.index); gradRoot.picked = 0; gradRoot.commit(list) }
                            Keys.onLeftPressed: gradRoot.change(stopMark.index, { at: Math.max(0, stopMark.stop.at - 0.01) })
                            Keys.onRightPressed: gradRoot.change(stopMark.index, { at: Math.min(1, stopMark.stop.at + 0.01) })
                            property real pressX: 0
                            property real startAt: 0
                            property bool moved: false
                            onPressed: (mouse) => { gradRoot.picked = stopMark.index; pressX = mapToItem(bar, mouse.x, 0).x; startAt = stopMark.stop.at; moved = false }
                            // The mark follows the pointer; the stop changes once, on release.
                            onPositionChanged: (mouse) => {
                                const at = Math.max(0, Math.min(1, startAt + (mapToItem(bar, mouse.x, 0).x - pressX) / Math.max(1, bar.width)))
                                stopMark.dragAt = at
                                moved = true
                            }
                            onReleased: (mouse) => {
                                const at = stopMark.dragAt
                                stopMark.dragAt = -1
                                if (moved && at >= 0)
                                    gradRoot.change(stopMark.index, { at: at })
                            }
                            onCanceled: stopMark.dragAt = -1
                        }
                    }
                }
            }
            RowLayout {
                width: parent.width
                spacing: 6
                readonly property var stop: gradRoot.stops[Math.min(gradRoot.picked, gradRoot.stops.length - 1)] || ({ at: 0, color: "#ffffffff" })
                readonly property int at: Math.min(gradRoot.picked, gradRoot.stops.length - 1)
                ColorSwatch {
                    objectName: "ecGradientColor"
                    value: { const c = Qt.color(parent.stop.color); return Qt.rgba(c.r, c.g, c.b, 1) }
                    onEdited: (v) => { const c = Qt.color(v), a = Qt.color(parent.stop.color).a; gradRoot.change(parent.at, { color: gradRoot.argb(Qt.rgba(c.r, c.g, c.b, a)) }) }
                }
                HotNumber {
                    objectName: "ecGradientOpacity"
                    Layout.preferredWidth: 56
                    value: Math.round(Qt.color(parent.stop.color).a * 100)
                    from: 0; to: 100; decimals: 0; suffix: " %"
                    onEdited: (v) => { const c = Qt.color(parent.stop.color); gradRoot.change(parent.at, { color: gradRoot.argb(Qt.rgba(c.r, c.g, c.b, v / 100)) }) }
                }
                HotNumber {
                    objectName: "ecGradientLocation"
                    Layout.preferredWidth: 56
                    value: Math.round(parent.stop.at * 100)
                    from: 0; to: 100; decimals: 0; suffix: " %"
                    onEdited: (v) => gradRoot.change(parent.at, { at: v / 100 })
                }
                IconButton { hostWindow: controls.hostWindow;
                    objectName: "ecGradientRemove"
                    icon: "trash"; iconSize: 12
                    enabled: gradRoot.stops.length > 2
                    tip: qsTr("Delete Stop")
                    onClicked: { const list = gradRoot.stops.filter((s, i) => i !== parent.at); gradRoot.picked = 0; gradRoot.commit(list) }
                }
                Item { Layout.fillWidth: true }
            }
        }
    }
    // An image layer's file: its name, and Replace to pick another.
    Component {
        id: colorEditor
        Item {
            id: colorRoot
            property var entry
            property int clipId
            property int effectIndex
            height: 20
            // Keyframed (its stopwatch on): a change, picked with the
            // eyedropper or typed, keys the color at the playhead.
            readonly property bool animated: !!entry && entry.animated === true
            readonly property var keys: animated ? entry.keys : []
            readonly property bool onKey: animated && keys.some(f => Math.abs(f - controls.playhead) < 0.5)
            ColorSwatch {
                value: colorRoot.entry ? colorRoot.entry.value : "#ffffff"
                dropperPurpose: colorRoot.entry ? "swatch:ec:" + colorRoot.clipId + ":" + colorRoot.effectIndex + ":" + colorRoot.entry.key : ""
                onEdited: (v) => timeline.setColor(colorRoot.clipId, colorRoot.effectIndex, colorRoot.entry.key, v, program.position)
            }
            Row {
                objectName: "ecColorKeyNavigator"
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: colorRoot.animated
                readonly property bool hasPrev: colorRoot.animated && colorRoot.keys.some(f => f < controls.playhead - 0.5)
                readonly property bool hasNext: colorRoot.animated && colorRoot.keys.some(f => f > controls.playhead + 0.5)
                NavButton {
                    iconSize: 17
                    icon: "kfPrev"
                    enabled: parent.hasPrev
                    ink: enabled ? Style.keyInk : Style.keyInkOff
                    tip: qsTr("Go to Previous Keyframe")
                    onClicked: program.seek(Math.max(...colorRoot.keys.filter(f => f < program.position - 0.5)))
                }
                NavButton {
                    objectName: "ecColorAddKey"
                    icon: colorRoot.onKey ? "kfLinear" : "keyframeOutline"
                    iconSize: 13
                    ink: colorRoot.onKey ? Style.accentInk : Style.keyInk
                    tip: qsTr("Add/Remove Keyframe")
                    onClicked: colorRoot.onKey ? timeline.removeColorKey(colorRoot.clipId, colorRoot.effectIndex, colorRoot.entry.key, program.position)
                                               : timeline.setColor(colorRoot.clipId, colorRoot.effectIndex, colorRoot.entry.key, colorRoot.entry.value, program.position)
                }
                NavButton {
                    iconSize: 17
                    icon: "kfNext"
                    enabled: parent.hasNext
                    ink: enabled ? Style.keyInk : Style.keyInkOff
                    tip: qsTr("Go to Next Keyframe")
                    onClicked: program.seek(Math.min(...colorRoot.keys.filter(f => f > program.position + 0.5)))
                }
            }
        }
    }
    // A file the effect reads (Image Matte Key's matte): its name and a
    // button that opens the file picker.
    Component {
        id: curveEditor
        Item {
            id: curveRoot
            property var entry
            property int clipId
            property int effectIndex
            height: 140
            CurveEditor {
                width: Math.min(140, curveRoot.width)
                height: width
                curveKey: curveRoot.entry ? curveRoot.entry.key : ""
                // Filter Curve EQ's curve is flat (0 dB) at the middle.
                flat: curveKey === "curve"
                value: curveRoot.entry ? curveRoot.entry.value || "" : ""
                lineColor: curveKey === "curveRed" ? Style.curveRed : curveKey === "curveGreen" ? Style.curveGreen : curveKey === "curveBlue" ? Style.curveBlue : Style.strong
                onEdited: (v) => timeline.setString(curveRoot.clipId, curveRoot.effectIndex, curveKey, v)
            }
        }
    }
    Component {
        id: fontEditor
        PComboBox {
            property var entry
            property int clipId
            property int effectIndex
            readonly property var families: Ui.fontFamilies()
            readonly property string fontName: entry ? entry.value : ""
            model: families
            // A font that isn't installed shows by name, not as the list's first.
            currentIndex: families.indexOf(fontName)
            displayText: currentIndex >= 0 ? currentText : qsTr("%1 (not installed)").arg(fontName)
            onActivated: (index) => timeline.setString(clipId, effectIndex, "font", families[index])
        }
    }
    // A file the effect or layer reads: a graphic's image (replaced through
    // Graphics Studio), Convolution Reverb's impulse, or a matte image.
    // Main's picked() stores the answer.
    Component {
        id: fileEditor
        RowLayout {
            id: fileRoot
            property var entry
            property int clipId
            property int effectIndex
            readonly property string key: entry ? entry.key : ""
            readonly property string file: entry && entry.value ? String(entry.value) : ""
            // Set but gone from disk (moved, renamed, another computer's
            // path): the render falls back (a sprite draws dots), so it's said
            // here, with the path, and Browse relinks it.
            readonly property bool missing: file !== "" && timeline.fileMissing(file)
            height: 22
            spacing: 6
            Text {
                objectName: "effectFileName"
                Layout.fillWidth: true
                text: fileRoot.file === "" ? qsTr("None")
                      : fileRoot.missing ? qsTr("%1 (missing)").arg(fileRoot.file.split("/").pop())
                      : fileRoot.file.split("/").pop()
                color: fileRoot.missing ? Style.danger : fileRoot.file !== "" ? Style.text : Style.textFaint
                font.pixelSize: Style.body
                elide: Text.ElideMiddle
                HoverHandler { id: fileHover }
                PTip {
                    visible: fileHover.hovered && fileRoot.file !== ""
                    text: fileRoot.missing ? qsTr("Not found: %1").arg(fileRoot.file) : fileRoot.file
                }
            }
            PButton {
                id: fromProject
                visible: fileRoot.key === "sprite"
                implicitHeight: 20
                text: qsTr("Project…")
                onClicked: controls.openSpriteMenu({ clipId: fileRoot.clipId, index: fileRoot.effectIndex }, fromProject)
            }
            PButton {
                visible: fileRoot.key === "sprite" && !!(fileRoot.entry && fileRoot.entry.value)
                implicitHeight: 20
                text: qsTr("Clear")
                onClicked: timeline.setString(fileRoot.clipId, fileRoot.effectIndex, "sprite", "")
            }
            PButton {
                implicitHeight: 20
                objectName: "effectFileBrowse"
                text: fileRoot.missing ? qsTr("Relink…") : fileRoot.key === "path" ? qsTr("Replace…") : qsTr("Browse…")
                onClicked: {
                    if (fileRoot.key === "path") {
                        graphicsPanel.pendingReplace = { clipId: fileRoot.clipId, index: fileRoot.effectIndex }
                        Ui.run("graphics.newLayerFromFile")
                    } else if (fileRoot.key === "impulseFile") {
                        win.openFiles("effectFile:" + fileRoot.clipId + ":" + fileRoot.effectIndex + ":" + fileRoot.key, qsTr("Load Impulse"), false,
                                      qsTr("Audio files"), ["*.wav", "*.aif", "*.aiff", "*.flac", "*.mp3", "*.ogg"])
                    } else {
                        win.openFiles("effectFile:" + fileRoot.clipId + ":" + fileRoot.effectIndex + ":" + fileRoot.key, fileRoot.entry.label, false,
                                      qsTr("Images"), ["*.png", "*.jpg", "*.jpeg", "*.webp", "*.gif", "*.bmp", "*.tif", "*.tiff", "*.svg", "*.heic", "*.heif", "*.avif", "*.jxl", "*.tga", "*.ico", "*.icns", "*.psd", "*.exr", "*.dpx", "*.jp2"])
                    }
                }
            }
        }
    }
    // Noise Reduction's profile: captured from the In/Out range (or the
    // clip), or learnt from the quietest second when there is none.
    Component {
        id: noiseProfileEditor
        RowLayout {
            id: profileRoot
            property bool capturing: false
            property var entry
            property int clipId
            property int effectIndex
            property string note: ""
            readonly property bool captured: !!(entry && entry.value)
            height: 22
            spacing: 6
            Text {
                Layout.fillWidth: true
                text: profileRoot.note || (profileRoot.captured ? qsTr("Captured") : qsTr("Learning from the quietest second"))
                color: profileRoot.captured ? Style.text : Style.textFaint
                font.pixelSize: Style.body
                elide: Text.ElideRight
            }
            PButton {
                objectName: "captureNoiseProfile"
                implicitHeight: 20
                text: qsTr("Get Noise Profile")
                // Rendered and analysed on a worker; noiseProfileCaptured lands it.
                enabled: !profileRoot.capturing
                onClicked: {
                    profileRoot.capturing = timeline.captureNoiseProfileLater(profileRoot.clipId, profileRoot.effectIndex)
                    profileRoot.note = profileRoot.capturing ? qsTr("Listening…") : qsTr("Nothing to learn from: set In/Out over noise alone")
                }
                Connections {
                    target: timeline
                    function onNoiseProfileCaptured(id, index, seconds) {
                        if (!profileRoot.capturing || id !== profileRoot.clipId || index !== profileRoot.effectIndex)
                            return
                        profileRoot.capturing = false
                        profileRoot.note = seconds > 0 ? qsTr("Captured from %1 s").arg(seconds.toFixed(1))
                                                       : qsTr("Nothing to learn from: set In/Out over noise alone")
                    }
                }
            }
            PButton {
                visible: profileRoot.captured
                implicitHeight: 20
                text: qsTr("Clear")
                onClicked: { timeline.setString(profileRoot.clipId, profileRoot.effectIndex, "profile", ""); profileRoot.note = "" }
            }
        }
    }
    Component {
        id: choiceEditor
        PComboBox {
            property var entry
            property int clipId
            property int effectIndex
            model: entry && entry.choices ? entry.choices : []
            currentIndex: entry && entry.choices ? Math.max(0, entry.choices.indexOf(entry.value)) : 0
            onActivated: (index) => timeline.setString(clipId, effectIndex, entry.key, entry.choices[index])
        }
    }
}
