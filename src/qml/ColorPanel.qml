import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Shapes
import A1Edit

// Premiere 26's Color panel, under the Program Monitor in the Color
// workspace. Clip grades the selected video clip (or the top one under the
// playhead), Sequence the Sequence Style over every track. Each chip is an
// Adjustment: a Color Mode effect named Adjust 1, Adjust 2... with its own
// masks (the mask tools in the Tools panel add them), so Effect Controls
// shows and keyframes the same values. The dials edit the chosen
// Adjustment: Color & Contrast (for the whole picture or its Shadows,
// Midtones or Highlights), Color Shift (one swatch's colors at a time) and
// Detail.
Rectangle {
    id: panel
    color: Style.panel
    radius: Style.frameRadius
    border.color: Style.border
    RoundCorners {}
    clip: true

    Component.onCompleted: {
        Ui.colorPanel = panel
        // (Set here: inside those objects `panel` names their own property.)
        styleViewItem.panel = panel
        styleBrowser.panel = panel
    }
    // The mask tools belong to this workspace.
    onVisibleChanged: {
        if (!visible)
            acceptLatch()
        if (!visible && Ui.tool.startsWith("mask"))
            Ui.tool = "select"
        if (visible)
            refresh()
    }

    // ---- Target ---------------------------------------------------------------------
    // The level the operations area edits: "clip", "group" (a Custom
    // Group's operations, shared by its clips) or "sequence".
    property string scope: "clip"
    // Only while the panel shows (it ran on every playback frame hidden),
    // and again after edits that add or remove the clip under the playhead.
    readonly property int clipTargetId: {
        if (!visible)
            return lastClipTarget
        timeline.historyIndex
        program.position
        for (const id of timeline.selection)
            if (timeline.clipIsVideo(id))
                return id
        return timeline.topVideoClipAt(program.position)
    }
    property int lastClipTarget: 0
    // The Custom Group shown: picked from its menu, else the first one the
    // current clip belongs to.
    property int groupId: 0
    readonly property var clipGroups: { if (!visible) return lastClipGroups; timeline.historyIndex; return clipTargetId > 0 ? timeline.colorGroupsOf(clipTargetId) : [] }
    property var lastClipGroups: []
    // Kept only while shown (hidden, the binding reads it back: no loop).
    onClipGroupsChanged: if (visible) lastClipGroups = clipGroups
    readonly property int shownGroup: groupId > 0 && allGroups.some(g => g.id === groupId) ? groupId : (clipGroups.length ? clipGroups[0] : 0)
    // Hidden, the last list stays, so the picked Custom Group operation
    // isn't lost when the panel goes away and comes back.
    readonly property var allGroups: { if (!visible) return lastGroups; timeline.historyIndex; return timeline.colorGroups() }
    property var lastGroups: []
    onAllGroupsChanged: if (visible) lastGroups = allGroups
    readonly property string groupName: { const g = allGroups.find(g => g.id === shownGroup); return g ? g.name : "" }
    function idOf(which) { return which === "sequence" ? timeline.styleClipId : which === "group" ? shownGroup : clipTargetId }
    readonly property int targetId: idOf(scope)
    property var clipData: ({})
    property var styleData: ({})
    property var groupData: ({})
    // Replaced only when they changed, keeping what didn't (Ui.shareClip):
    // a dial drag then redraws that dial, not the chips and every control.
    function refresh() {
        if (!visible)
            return
        clipData = Ui.shareClip(clipTargetId, program.position, clipData)
        styleData = Ui.shareClip(timeline.styleClipId, program.position, styleData)
        groupData = shownGroup > 0 ? Ui.shareClip(shownGroup, program.position, groupData) : ({})
    }
    onClipTargetIdChanged: { lastClipTarget = clipTargetId; clipPick = 0; picked = []; refresh() }
    onShownGroupChanged: { groupPick = 0; refresh() }
    Connections { target: timeline; function onChanged() { panel.refresh() } }
    Connections {
        target: program
        // Hidden, nothing to refresh: it started the timer 8 times a second
        // during playback for refresh() to return at once.
        enabled: panel.visible
        function onPositionChanged() { if (!refreshTimer.running) refreshTimer.start() }
    }
    Timer { id: refreshTimer; interval: program.playing ? 120 : 40; onTriggered: panel.refresh() }

    function isOperation(e) { return e.type === "colorMode" || e.type === "colorStyle" }
    readonly property var clipAdjustments: Ui.stable("color.clipAdjustments", (clipData.effects || []).filter(isOperation))
    readonly property var styleAdjustments: Ui.stable("color.styleAdjustments", (styleData.effects || []).filter(isOperation))
    readonly property var groupAdjustments: Ui.stable("color.groupAdjustments", (groupData.effects || []).filter(isOperation))
    property int clipPick: 0
    property int stylePick: 0
    property int groupPick: 0
    function listOf(which) { return which === "sequence" ? styleAdjustments : which === "group" ? groupAdjustments : clipAdjustments }
    function pickOf(which) { return which === "sequence" ? stylePick : which === "group" ? groupPick : clipPick }
    readonly property var targetData: scope === "sequence" ? styleData : scope === "group" ? groupData : clipData
    readonly property var adjustments: listOf(scope)
    readonly property int pick: pickOf(scope)
    readonly property var current: adjustments.length ? adjustments[Math.min(pick, adjustments.length - 1)] : null
    readonly property bool styleCurrent: current !== null && current.type === "colorStyle"
    // Operations picked with Ctrl-click (effect indexes at the current level),
    // for turning several off, resetting or deleting them together.
    property var picked: []
    function pickedOrCurrent() { return picked.length ? picked : current ? [current.index] : [] }
    readonly property var masks: Ui.stable("color.masks", current ? (targetData.effects || []).filter(e => e.type === "colorMask" && e.adjustment === current.index) : [])
    property var hudLabels: ({}) // param key -> its dial's label
    readonly property var values: {
        const map = {}
        if (current)
            for (const p of current.params)
                map[p.key] = p.value
        return map
    }
    readonly property bool canEdit: targetId > 0
    function value(key, fallback) { return values[key] !== undefined ? values[key] : fallback }
    // "Adjustment (Adjust 1)" in Effect Controls is "Adjust 1" here.
    function chipName(fx) { return fx.instance || fx.name }

    // ---- Edits ----------------------------------------------------------------------
    // The Adjustment the dials edit, adding Adjust 1 (or Sequence Style 1)
    // when there is none yet.
    function ensure() {
        if (!canEdit)
            return -1
        if (current)
            return current.index
        return addAdjustment(scope)
    }
    function setPick(which, at) {
        if (which === "sequence") stylePick = at
        else if (which === "group") groupPick = at
        else clipPick = at
    }
    function afterAdd(which, index) {
        refresh()
        if (index >= 0)
            setPick(which, Math.max(0, listOf(which).findIndex(e => e.index === index)))
        return index
    }
    function addAdjustment(which) {
        scope = which
        const id = idOf(which)
        if (!id)
            return -1
        return afterAdd(which, timeline.addColorAdjustment(id))
    }
    function addStyle(which, preset) {
        scope = which
        const id = idOf(which)
        if (!id)
            return -1
        return afterAdd(which, timeline.addColorStyle(id, preset || {}))
    }
    // A Custom Group's operations (from the Clip Grid's menu).
    function showGroup(id) {
        groupId = id
        scope = "group"
    }
    function choose(which, at, modifiers) {
        if (modifiers && (modifiers & Qt.ControlModifier) && which === scope) {
            const index = listOf(which)[at].index
            picked = picked.includes(index) ? picked.filter(i => i !== index) : picked.concat([index])
            return
        }
        if (which !== scope)
            picked = []
        scope = which
        setPick(which, at)
        if (!(modifiers & Qt.ControlModifier))
            picked = []
    }
    function removeAdjustment(which, fx) {
        const indexes = which === scope && picked.length ? picked : [fx.index]
        // The pick moves back only when what went was at or before it.
        const list = listOf(which), at = pickOf(which)
        const shown = list.length ? list[Math.min(at, list.length - 1)] : null
        const before = shown ? indexes.some(i => i <= shown.index) : false
        timeline.removeColorOperations(idOf(which), indexes)
        picked = []
        if (before)
            setPick(which, Math.max(0, at - 1))
    }
    function hud(key, v) {
        if (typeof prefs === "undefined" || (!prefs.colorHud && !prefs.colorModeHud) || typeof v !== "number")
            return
        let base = key.replace(/[SMH]$|[0-9]$/, "")
        if (base.startsWith("balance"))
            base = "balance"
        else if (base === "shiftWidth")
            base = "hueShift"
        // The dial's own (translated) label; the key spelled out only for a
        // control without one.
        const name = panel.hudLabels[key] || panel.hudLabels[base] || key.replace(/[SMH]$|[0-9]$/, "").replace(/([A-Z])/g, " $1").replace(/^./, c => c.toUpperCase())
        Ui.colorHud = name + "  " + (Math.abs(v) < 10 ? v.toFixed(2) : v.toFixed(1))
        if (prefs.colorHud)
            Ui.colorHudStamp = Date.now()
        // Color Mode's scope HUD, for the control being adjusted.
        if (prefs.colorModeHud) {
            Ui.colorHudName = name
            Ui.colorHudValue = v
            Ui.colorHudMark = hudMark(key, base, v)
            Ui.colorHudKey = base
            Ui.colorScopeStamp = Date.now()
        }
    }
    // What the HUD marks on its scope for a control (Ui.colorHudMark), from
    // the same numbers the Color Mode operation reads (ColorOp::ColorMode).
    function hudMark(key, base, v) {
        const range = /[SMH]$/.test(key) ? key.slice(-1) : ""
        const at = (k, fallback) => k === key ? v : value(k, fallback)
        switch (base) {
        case "contrast":
        case "pivot":
            // Contrast turns about the pivot; the ranges about their own middles.
            return { kind: "level", label: qsTr("PIVOT"), number: range ? 0 : at("pivot", 0),
                     level: range ? { S: 0.2, M: 0.5, H: 0.8 }[range] : 0.5 + 0.4 * at("pivot", 0) }
        case "black": {
            const k = 0.2 * v // where black lands: lifted, or crushed below the floor
            return { kind: "level", label: qsTr("BLACK"), number: v, level: k >= 0 ? k : k / (1 + k) }
        }
        case "temperature":
            return { kind: "hue", hue: v >= 0 ? 30 : 210, amount: Math.min(1, Math.abs(v)), number: v }
        case "tint":
            return { kind: "hue", hue: v >= 0 ? 300 : 120, amount: Math.min(1, Math.abs(v)), number: v }
        case "balance": {
            const x = at("balanceX" + range, 0), y = at("balanceY" + range, 0)
            return { kind: "hue", hue: Math.atan2(y, x) * 180 / Math.PI, amount: Math.min(1, Math.hypot(x, y)), number: Math.hypot(x, y) }
        }
        case "hueShift":
        case "satShift":
        case "lumShift":
            return { kind: "hue", hue: swatchHue(panel.slot), amount: 1, number: v, swatch: true }
        }
        return {}
    }
    function set(key, v) {
        const index = ensure()
        if (index < 0)
            return
        timeline.setParam(targetId, index, key, v, program.position)
        hud(key, v)
    }
    function setMany(map, label) {
        const index = ensure()
        if (index < 0)
            return
        timeline.setParams(targetId, index, map, program.position, label)
        const first = Object.keys(map)[0]
        hud(first, map[first])
    }
    // ---- Latching 2D controls ------------------------------------------------------
    // The latched dial: the pointer moves it until a click, Return or
    // Escape accepts. One shared overlay and key catcher serve every dial.
    property var latched: null
    property point latchStart
    property real latchValue
    property real latchSecond
    property bool latchStarted: false
    onLatchedChanged: Ui.colorLatched = latched !== null
    function latch(d) {
        if (latched)
            acceptLatch()
        latched = d
        latchStarted = false
        hud(d.key, d.value) // its HUD shows on the click, before any move
        timeline.beginGesture()
        latchKeys.forceActiveFocus()
    }
    function acceptLatch() {
        if (!latched)
            return
        latched = null
        timeline.endGesture()
    }
    // A Color Mode shortcut latches a dial by its key.
    function latchKey(baseKey) {
        if (!visible || styleCurrent)
            return false
        const d = findDial(groupsView.contentItem, "colorDial_" + baseKey)
        if (!d)
            return false
        latch(d)
        return true
    }
    function findDial(item, name) {
        if (!item)
            return null
        if (item.objectName === name && item.visible)
            return item
        for (const c of item.children) {
            const r = findDial(c, name)
            if (r)
                return r
        }
        return null
    }
    // A pointer offset as fractions of a control's ranges, by the Color
    // Control Options: sensitivity (linked or per axis), the slow-down
    // modifier, Shift or Lock to Axis keeping to the larger axis, and
    // directional stability holding the smaller axis still until it's meant.
    function dragDelta(dx, dy, modifiers, twoD) {
        const fineHeld = prefs.colorFineKey === "ctrl" ? (modifiers & Qt.ControlModifier) : (modifiers & Qt.AltModifier)
        const fine = fineHeld ? 1 / Math.max(1, prefs.colorFineMultiplier) : 1
        const sv = Math.max(1, prefs.colorSensitivity) / 100
        const sh = Math.max(1, prefs.colorLinkSensitivity ? prefs.colorSensitivity : prefs.colorSensitivityH) / 100
        let x = twoD ? dx : 0, y = dy
        if (twoD) {
            if (prefs.colorLockAxis || (modifiers & Qt.ShiftModifier)) {
                if (Math.abs(x) > Math.abs(y)) y = 0
                else x = 0
            } else if (prefs.colorStability > 0) {
                const st = prefs.colorStability
                if (Math.abs(x) < Math.abs(y))
                    x = Math.abs(x) <= st ? 0 : x - Math.sign(x) * st
                else
                    y = Math.abs(y) <= st ? 0 : y - Math.sign(y) * st
            }
        }
        return { x: x * sh * fine / 240, y: y * sv * fine / 240 }
    }
    onStyleCurrentChanged: acceptLatch()

    // ---- Copying a control, a zone or a group between clips ---------------------------
    // One menu for every dial: Copy the control (both its values), the
    // zone (Global, Shadows, Midtones or Highlights: its contrast,
    // exposure, temperature, balance and saturation) or the whole group;
    // Paste here, or to the clips picked in the Clip Grid.
    property string valueMenuLabel: ""
    property var valueMenuKeys: []
    property string valueMenuGroup: ""
    function openValueMenu(label, keys, item) {
        valueMenuLabel = label
        valueMenuKeys = keys
        valueMenuGroup = contrastKeys.includes(keys[0]) ? "contrast" : shiftKeys.includes(keys[0]) || keys[0].startsWith("shiftWidth") ? "shift" : "detail"
        valueMenu.popup(item)
    }
    function zoneKeys() {
        return ["contrast", "exposure", "temperature", "balanceX", "balanceY", "saturation"].map(k => k + range)
                .concat(range === "" ? ["pivot", "black", "tint"] : [])
    }
    readonly property string zoneName: range === "S" ? qsTr("Shadows") : range === "M" ? qsTr("Midtones") : range === "H" ? qsTr("Highlights") : qsTr("Global")
    function copyValues(keys, label) {
        const map = {}
        for (const k of keys)
            if (values[k] !== undefined)
                map[k] = values[k]
        Ui.colorValueClipboard = { label: label, values: map }
    }
    function pasteValues(ids) {
        const clip = Ui.colorValueClipboard
        if (!clip || Object.keys(clip.values).length === 0)
            return
        if (ids)
            timeline.pasteColorValues(ids, clip.values, qsTr("Paste %1").arg(clip.label))
        else
            setMany(clip.values, qsTr("Paste %1").arg(clip.label))
    }
    readonly property alias valueMenu: valueMenu
    PMenu {
        id: valueMenu
        objectName: "colorValueMenu"
        PMenuItem { objectName: "colorCopyControl"; text: qsTr("Copy %1").arg(panel.valueMenuLabel); onTriggered: panel.copyValues(panel.valueMenuKeys, panel.valueMenuLabel) }
        PMenuItem {
            objectName: "colorCopyZone"
            text: qsTr("Copy Zone (%1)").arg(panel.zoneName)
            onTriggered: panel.copyValues(panel.zoneKeys(), qsTr("%1 Zone").arg(panel.zoneName))
        }
        PMenuItem {
            objectName: "colorCopyGroup"
            text: panel.valueMenuGroup === "contrast" ? qsTr("Copy Color & Contrast") : panel.valueMenuGroup === "shift" ? qsTr("Copy Color Shift") : qsTr("Copy Detail")
            onTriggered: {
                const keys = panel.valueMenuGroup === "contrast" ? panel.contrastKeys
                           : panel.valueMenuGroup === "shift" ? panel.shiftKeys.concat([1, 2, 3, 4, 5, 6, 7, 8].map(n => "shiftWidth" + n))
                           : panel.detailKeys.concat(["textureRadius", "textureThreshold", "sharpRadius", "sharpThreshold"])
                panel.copyValues(keys, text.replace(/^Copy /, ""))
            }
        }
        PMenuSeparator {}
        PMenuItem {
            objectName: "colorPasteValues"
            text: Ui.colorValueClipboard ? qsTr("Paste %1").arg(Ui.colorValueClipboard.label) : qsTr("Paste")
            enabled: Ui.colorValueClipboard !== null
            onTriggered: panel.pasteValues(null)
        }
        PMenuItem {
            text: qsTr("Paste to Clips Picked in the Clip Grid")
            enabled: Ui.colorValueClipboard !== null && Ui.clipGrid !== null && Ui.clipGrid.picked.length > 0
            onTriggered: panel.pasteValues(Ui.clipGrid.picked)
        }
    }

    // ---- Clip Grid thumbnails dropped on the Custom Group level ----------------------
    // They join the group shown, or make a new one. The Clip Grid asks with
    // a point in window coordinates while dragging (hover) and on release.
    property Item groupColumn: null
    property bool groupDropHot: false
    function overGroups(p) {
        if (!visible || !groupColumn)
            return false
        const q = groupColumn.mapFromItem(null, p.x, p.y)
        return q.x >= -6 && q.y >= -6 && q.x <= groupColumn.width + 6 && q.y <= groupColumn.height + 6
    }
    function groupDropAt(p, ids, dropped) {
        const over = overGroups(p)
        groupDropHot = over && !dropped
        if (!over || !dropped || !ids || ids.length === 0)
            return false
        if (shownGroup > 0)
            timeline.addToColorGroups([shownGroup], ids)
        else
            showGroup(timeline.addColorGroup("", ids))
        return true
    }

    // Back to the defaults, as one undo step.
    function resetKeys(keys, label) {
        if (!current)
            return
        const map = {}
        for (const p of current.params)
            if (keys.includes(p.key))
                map[p.key] = p.defaultValue
        timeline.setParams(targetId, current.index, map, program.position, label)
    }

    // ---- Masks ---------------------------------------------------------------------
    readonly property var maskKinds: ({ maskEllipse: 1, maskRect: 2, maskPen: 4, maskObject: 5, maskHsl: 6, maskLuma: 7 })
    // A point of the frame (fractions) on the target's layer, which may be
    // moved, scaled or turned (the same sums as the Monitor's mask overlay).
    function toLayer(fx, fy) {
        const g = timeline.layerGeometry(targetId, program.position)
        if (!g.w)
            return { x: fx, y: fy }
        const px = fx * timeline.frameWidth - g.cx - g.ax, py = fy * timeline.frameHeight - g.cy - g.ay
        const a = -g.rotation * Math.PI / 180, c = Math.cos(a), sn = Math.sin(a)
        return { x: (c * px - sn * py + g.ax) / g.w + 0.5, y: (sn * px + c * py + g.ay) / g.h + 0.5 }
    }
    // A mask on the current Adjustment from a mask tool's click at fx, fy
    // (fractions of the frame) or drag (`box`, fractions of the frame).
    property var pendingPen: null
    function addMask(tool, fx, fy, box) {
        const kind = maskKinds[tool]
        if (!kind || !canEdit)
            return false
        // Only Clip operations are masked (and so tracked).
        if (scope !== "clip") {
            Ui.toast(qsTr("Only Clip operations can be masked. Pick an operation at the Clip level, or move this one there."))
            return false
        }
        const index = ensure()
        if (index < 0)
            return false
        let layerBox = {}
        if (kind <= 2) {
            if (box) {
                const a = toLayer(box.x, box.y), b = toLayer(box.x + box.w, box.y + box.h)
                layerBox = { x: Math.min(a.x, b.x), y: Math.min(a.y, b.y), w: Math.abs(b.x - a.x), h: Math.abs(b.y - a.y) }
            } else {
                const p = toLayer(fx, fy)
                fx = p.x
                fy = p.y
            }
        }
        // The object, HSL and luminance picks render the frame: on a worker,
        // and the mask is picked when it lands (onColorMaskAdded).
        if (kind >= 5) {
            pendingMask = { id: targetId, kind: kind, select: scope === "clip" }
            if (!timeline.addColorMaskLater(targetId, index, kind, program.position, fx, fy, layerBox)) {
                pendingMask = null
                return false
            }
            return true
        }
        const at = timeline.addColorMask(targetId, index, kind, program.position, fx, fy, layerBox)
        if (at < 0)
            return false
        if (scope === "clip")
            timeline.selectIds([targetId])
        Ui.pickMask(targetId, at)
        if (kind === 4) {
            // Its path comes from the clicks that follow.
            pendingPen = { id: targetId, index: at }
            Ui.maskDrawClip = targetId
        }
        return true
    }
    property var pendingMask: null
    Connections {
        target: timeline
        function onColorMaskAdded(id, kind, at) {
            const pending = panel.pendingMask
            if (!pending || pending.id !== id || pending.kind !== kind)
                return
            panel.pendingMask = null
            if (at < 0)
                return
            if (pending.select)
                timeline.selectIds([id])
            Ui.pickMask(id, at)
        }
    }
    // A Pen mask given up on before its path closed goes away again.
    Connections {
        target: Ui
        function onMaskDrawClipChanged() {
            const pen = panel.pendingPen
            if (Ui.maskDrawClip !== 0 || !pen)
                return
            panel.pendingPen = null
            const fx = (timeline.clip(pen.id).effects || [])[pen.index]
            // Guarded: the operation at that index may have changed meanwhile.
            const shapeParam = fx && fx.type === "colorMask" ? (fx.params || []).find(p => p.key === "maskShape") : null
            if (shapeParam && shapeParam.value < 1) {
                timeline.removeEffect(pen.id, pen.index)
                Ui.pickMask(0, -1)
            }
        }
    }

    // ---- Eyedroppers ----------------------------------------------------------------
    function toggleDropper(purpose) {
        if (ScopeSource.picking && ScopeSource.pickPurpose === purpose)
            ScopeSource.cancelPick()
        else
            ScopeSource.startPick(purpose)
    }
    function dropperOn(purpose) { return ScopeSource.picking && ScopeSource.pickPurpose === purpose }
    function clampTo(v, lo, hi) { return Math.max(lo, Math.min(hi, v)) }
    Connections {
        target: ScopeSource
        function onPicked(purpose, color) {
            if (purpose === "colorPanel:temperature") {
                // The picked color should come out gray: Temperature scales
                // red up and blue down by a quarter of its value, Tint
                // green against both (colorlut.cpp, ColorMode).
                const r = color.r, g = color.g, b = color.b, m = (r + b) / 2
                const suffix = panel.range
                const t = panel.value("temperature" + suffix, 0) + (b - r) / Math.max(0.02, 0.25 * (r + b))
                const map = {}
                map["temperature" + suffix] = Math.round(panel.clampTo(t, -1, 1) * 100) / 100
                if (suffix === "")
                    map.tint = Math.round(panel.clampTo(panel.value("tint", 0) + (g - m) / Math.max(0.02, 0.2 * g + 0.1 * m), -1, 1) * 100) / 100
                panel.setMany(map, qsTr("Temperature Eyedropper"))
            } else if (purpose === "colorPanel:shift") {
                if (color.hsvSaturation < 0.05 || color.hsvHue < 0) {
                    Ui.toast(qsTr("That's a gray: there's no hue to shift."))
                    return
                }
                panel.set("shiftHue" + panel.slot, Math.round(color.hsvHue * 360))
            }
        }
    }

    // ---- What the dials edit -------------------------------------------------------
    // Color & Contrast's range: "" the whole picture, S, M or H.
    property string range: ""
    // Zones are analyzed from the frame the first time one is picked on an
    // Adjustment (and again from the analyze button): where its Shadows
    // end and Highlights start, from the picture's 25 % and 75 % levels.
    onRangeChanged: if (range !== "" && current && value("zoneShadow", 0.5) === 0.5 && value("zoneHighlight", 0.5) === 0.5) analyzeZones()
    property bool zonePending: false
    function analyzeZones() {
        if (zonePending || !current)
            return
        zonePending = true
        ScopeSource.watch(true)
        zoneTimer.restart()
    }
    function finishZones() {
        zonePending = false
        zoneTimer.stop()
        ScopeSource.watch(false)
        const levels = ScopeSource.levels()
        if (levels.shadowZone === undefined) {
            Ui.toast(qsTr("Analyzing zones needs the Program monitor showing the clip."))
            return
        }
        const index = ensure()
        if (index >= 0)
            timeline.setParams(targetId, index, { zoneShadow: Math.round(levels.shadowZone * 100) / 100,
                                                  zoneHighlight: Math.round(levels.highlightZone * 100) / 100 },
                               program.position, qsTr("Analyze Zones"))
    }
    Timer { id: zoneTimer; interval: 1500; onTriggered: if (panel.zonePending) panel.finishZones() }
    Connections {
        target: ScopeSource
        enabled: panel.zonePending
        function onFrameChanged() { panel.finishZones() }
    }
    property bool showMidtones: false
    property int slot: 1 // the Color Shift swatch
    readonly property int slotCount: Math.round(value("shiftCount", 5))
    onSlotCountChanged: if (slot > slotCount) slot = 1
    readonly property var contrastKeys: {
        const keys = ["contrast", "pivot", "exposure", "black", "temperature", "tint", "saturation", "balanceX", "balanceY"]
        for (const s of ["S", "M", "H"])
            for (const k of ["contrast", "exposure", "temperature", "balanceX", "balanceY", "saturation"])
                keys.push(k + s)
        return keys
    }
    readonly property var shiftKeys: {
        const keys = []
        for (let i = 1; i <= 8; ++i)
            keys.push("hueShift" + i, "satShift" + i, "lumShift" + i)
        return keys
    }
    readonly property var detailKeys: ["texture", "sharpness"]
    // A swatch's hue; before there is an Adjustment, Color Mode's defaults.
    readonly property var defaultHues: [0, 30, 225, 270, 330, 120, 60, 180]
    function swatchHue(n) { return value("shiftHue" + n, defaultHues[n - 1] || 0) }
    function hueColor(degrees) { return Qt.hsva(((degrees % 360) + 360) % 360 / 360, 0.72, 0.86, 1) }

    // ---- Layout ---------------------------------------------------------------------
    // The operations area: Clip, Custom Group and Sequence, applied in that
    // order, each with its operations (Adjust or Style). Click a chip to edit
    // it, Ctrl-click to pick several, drag to reorder, right-click for the rest.
    Row {
        id: scopes
        x: 14
        y: 10
        spacing: 14
        Repeater {
            model: [{ id: "clip", label: qsTr("Clip"), icon: "clipBars" }, { id: "group", label: qsTr("Custom Group"), icon: "grid" },
                    { id: "sequence", label: qsTr("Sequence"), icon: "sequence" }]
            Column {
                id: scopeColumn
                required property var modelData
                readonly property string which: modelData.id
                readonly property var list: panel.listOf(which)
                readonly property bool active: panel.scope === which
                readonly property int picked: panel.pickOf(which)
                readonly property int ownerId: panel.idOf(which)
                spacing: 6
                // Clip Grid thumbnails dragged here (groupDropAt) light it up.
                Item {
                    width: 0
                    height: 0
                    visible: scopeColumn.which === "group"
                    Component.onCompleted: if (scopeColumn.which === "group") panel.groupColumn = scopeColumn
                    Rectangle {
                        objectName: "colorGroupDrop"
                        y: -parent.y
                        width: scopeColumn.width
                        height: scopeColumn.height
                        visible: panel.groupDropHot
                        color: "transparent"; border.color: Style.accent; border.width: 2; radius: 4
                    }
                }
                Row {
                    spacing: 6
                    height: 18
                    Icon { anchors.verticalCenter: parent.verticalCenter; name: scopeColumn.modelData.icon; size: 13; color: scopeColumn.active ? Style.accent : Style.textDim }
                    Text {
                        id: levelLabel
                        objectName: "colorLevel_" + scopeColumn.which
                        anchors.verticalCenter: parent.verticalCenter
                        text: scopeColumn.which === "group" && panel.groupName !== "" ? panel.groupName : scopeColumn.modelData.label
                        color: scopeColumn.active ? Style.strong : Style.textDim
                        font.pixelSize: Style.body
                        MouseArea {
                            anchors.fill: parent
                            onClicked: {
                                if (scopeColumn.which === "group")
                                    groupMenu.popup(levelLabel, 0, levelLabel.height)
                                else
                                    panel.scope = scopeColumn.which
                            }
                        }
                    }
                    Icon { visible: scopeColumn.which === "group"; anchors.verticalCenter: parent.verticalCenter; name: "chevronDown"; size: 10; color: Style.textDim }
                }
                Rectangle {
                    objectName: "colorScope_" + scopeColumn.which
                    width: Math.max(120, chips.width + 12)
                    height: 32
                    radius: 4
                    color: "transparent"
                    border.color: scopeColumn.active ? Style.gray(0.45) : Style.line
                    MouseArea { anchors.fill: parent; onClicked: panel.scope = scopeColumn.which }
                    Row {
                        id: chips
                        x: 6
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 4
                        // Every clip shows its Adjust 1 (and the sequence its
                        // Sequence Style) before it exists: the first edit makes it.
                        Rectangle {
                            objectName: "colorChipPlaceholder_" + scopeColumn.which
                            visible: scopeColumn.list.length === 0 && scopeColumn.ownerId > 0
                            width: placeholderText.width + 16
                            height: 24
                            radius: 4
                            color: scopeColumn.active ? Style.gray(0.24) : Style.gray(0.17)
                            border.color: scopeColumn.active ? Style.gray(0.4) : "transparent"
                            Text {
                                id: placeholderText
                                anchors.centerIn: parent
                                text: scopeColumn.which === "sequence" ? qsTr("Sequence Style") : qsTr("Adjust 1")
                                color: Style.textDim
                                font.pixelSize: Style.body
                                font.italic: true
                            }
                            MouseArea { anchors.fill: parent; onClicked: panel.scope = scopeColumn.which }
                        }
                        Repeater {
                            // A count, so a dial drag (a new value in the
                            // operation) updates the chip instead of rebuilding it.
                            model: scopeColumn.list.length
                            Rectangle {
                                id: chip
                                required property int index
                                readonly property var modelData: scopeColumn.list[index] || ({})
                                readonly property bool chosen: scopeColumn.active && index === Math.min(scopeColumn.picked, scopeColumn.list.length - 1)
                                readonly property bool multi: scopeColumn.active && panel.picked.includes(modelData.index)
                                property bool renaming: false
                                objectName: "colorChip_" + panel.chipName(modelData)
                                width: chipRow.width + 14
                                height: 24
                                radius: 4
                                color: chosen || multi ? Style.gray(0.27) : chipMouse.containsMouse ? Style.hover : Style.gray(0.19)
                                border.color: multi ? Style.accent : chosen ? Style.gray(0.5) : "transparent"
                                opacity: modelData.enabled ? 1 : 0.5
                                Drag.active: chipMouse.drag.active
                                MouseArea {
                                    id: chipMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                                    drag.target: scopeColumn.list.length > 1 ? chip : null
                                    drag.axis: Drag.XAxis
                                    drag.threshold: 6
                                    property real homeX: 0
                                    onPressed: homeX = chip.x
                                    onReleased: {
                                        if (!drag.active && chip.x === homeX)
                                            return
                                        // Dropped: before the chip under its middle.
                                        const middle = chip.x + chip.width / 2
                                        let to = -1
                                        for (let i = 0; i < chips.children.length; ++i) {
                                            const other = chips.children[i]
                                            if (other !== chip && other.modelData !== undefined && other.visible && other.x + other.width / 2 > middle
                                                && (to < 0 || other.x < chips.children[to].x))
                                                to = i
                                        }
                                        const target = to >= 0 ? chips.children[to].modelData.index : -1
                                        chip.x = homeX
                                        if (target !== chip.modelData.index)
                                            timeline.moveColorOperation(scopeColumn.ownerId, chip.modelData.index, target)
                                    }
                                    onClicked: (event) => {
                                        panel.choose(scopeColumn.which, chip.index, event.modifiers)
                                        if (event.button === Qt.RightButton) {
                                            panel.menuLevel = scopeColumn.which
                                            panel.menuOp = chip.modelData
                                            chipMenu.popup()
                                        }
                                    }
                                    onDoubleClicked: chip.renaming = true
                                }
                                Row {
                                    id: chipRow
                                    x: 7
                                    anchors.verticalCenter: parent.verticalCenter
                                    spacing: 5
                                    Icon {
                                        anchors.verticalCenter: parent.verticalCenter
                                        name: chip.modelData.type === "colorStyle" ? "star" : scopeColumn.which === "sequence" ? "globe" : "halfCircle"
                                        size: 13; color: Style.text
                                    }
                                    Text {
                                        visible: !chip.renaming
                                        anchors.verticalCenter: parent.verticalCenter
                                        text: panel.chipName(chip.modelData)
                                        color: chip.chosen ? Style.strong : Style.text
                                        font.pixelSize: Style.body
                                    }
                                    TextInput {
                                        visible: chip.renaming
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: Math.max(60, contentWidth + 4)
                                        text: panel.chipName(chip.modelData)
                                        color: Style.strong
                                        font.pixelSize: Style.body
                                        selectByMouse: true
                                        onVisibleChanged: if (visible) { forceActiveFocus(); selectAll() }
                                        onAccepted: {
                                            if (text.trim() !== "")
                                                timeline.setString(scopeColumn.ownerId, chip.modelData.index, "instanceName", text.trim())
                                            chip.renaming = false
                                        }
                                        Keys.onEscapePressed: chip.renaming = false
                                        onActiveFocusChanged: if (!activeFocus) chip.renaming = false
                                    }
                                    // Its masks, on the chosen one: pick one to show
                                    // and edit it in the Program Monitor.
                                    IconButton {
                                        id: masksButton
                                        visible: chip.chosen && panel.masks.length > 0
                                        objectName: "colorChipMasks"
                                        width: 20
                                        height: 20
                                        icon: "maskPen"
                                        iconSize: 13
                                        checked: Ui.maskClip === panel.targetId && panel.masks.some(m => m.index === Ui.maskEffect)
                                        tip: qsTr("Masks")
                                        onClicked: maskMenu.popup(masksButton, 0, masksButton.height)
                                    }
                                }
                                Connections {
                                    target: panel
                                    function onRenameRequested(level, index) { if (level === scopeColumn.which && index === chip.modelData.index) chip.renaming = true }
                                }
                            }
                        }
                        IconButton {
                            id: addButton
                            objectName: "colorAdd_" + scopeColumn.which
                            width: 24
                            height: 24
                            icon: "plus"
                            iconSize: 13
                            enabled: scopeColumn.which === "sequence" || (scopeColumn.which === "clip" ? panel.clipTargetId > 0 : true)
                            tip: qsTr("Add Operation")
                            onClicked: {
                                panel.menuLevel = scopeColumn.which
                                if (scopeColumn.which === "group" && panel.shownGroup <= 0)
                                    groupMenu.popup(addButton, 0, addButton.height)
                                else
                                    addMenu.popup(addButton, 0, addButton.height)
                            }
                        }
                    }
                }
            }
        }
    }
    signal renameRequested(string level, int index)
    // The chip the shared menu is for.
    property string menuLevel: "clip"
    property var menuOp: null
    readonly property alias chipMenu: chipMenu
    // One menu for every chip.
    PMenu {
        id: chipMenu
        objectName: "colorChipMenu"
        PMenuItem { text: qsTr("Rename"); onTriggered: panel.renameRequested(panel.menuLevel, panel.menuOp.index) }
        PMenuItem {
            objectName: "colorChipDuplicate"
            text: qsTr("Duplicate")
            onTriggered: {
                const at = timeline.duplicateColorOperation(panel.idOf(panel.menuLevel), panel.menuOp.index)
                panel.afterAdd(panel.menuLevel, at)
            }
        }
        PMenuItem {
            objectName: "colorChipToggle"
            text: panel.menuOp && !panel.menuOp.enabled ? qsTr("Turn On") : qsTr("Turn Off")
            onTriggered: timeline.setColorOperationsEnabled(panel.idOf(panel.menuLevel), panel.menuLevel === panel.scope ? panel.pickedOrCurrent() : [panel.menuOp.index],
                                                            !panel.menuOp.enabled)
        }
        PMenuItem {
            objectName: "colorChipReset"
            text: panel.picked.length > 1 ? qsTr("Reset Operations") : qsTr("Reset")
            onTriggered: timeline.resetColorOperations(panel.idOf(panel.menuLevel), panel.menuLevel === panel.scope ? panel.pickedOrCurrent() : [panel.menuOp.index])
        }
        PMenu {
            title: qsTr("Move To")
            PMenuItem {
                text: qsTr("Clip"); enabled: panel.menuLevel !== "clip" && panel.clipTargetId > 0
                onTriggered: timeline.moveColorOperationTo(panel.idOf(panel.menuLevel), panel.menuOp.index, panel.clipTargetId)
            }
            PMenuItem {
                text: panel.groupName !== "" ? qsTr("Custom Group: %1").arg(panel.groupName) : qsTr("Custom Group")
                enabled: panel.menuLevel !== "group" && panel.shownGroup > 0
                onTriggered: timeline.moveColorOperationTo(panel.idOf(panel.menuLevel), panel.menuOp.index, panel.shownGroup)
            }
            PMenuItem {
                text: qsTr("Sequence"); enabled: panel.menuLevel !== "sequence"
                onTriggered: timeline.moveColorOperationTo(panel.idOf(panel.menuLevel), panel.menuOp.index, timeline.styleClipId)
            }
        }
        PMenuItem {
            text: qsTr("Copy Operation")
            onTriggered: Ui.gradeClipboard = timeline.copyGrade(panel.idOf(panel.menuLevel), panel.menuOp.index)
        }
        PMenuSeparator {}
        PMenuItem { objectName: "colorChipDelete"; text: qsTr("Delete"); onTriggered: panel.removeAdjustment(panel.menuLevel, panel.menuOp) }
    }
    // Add Operation: an Adjust (corrective) or a Style (creative, from the
    // Style Browser).
    readonly property alias addMenu: addMenu
    PMenu {
        id: addMenu
        objectName: "colorAddMenu"
        PMenuItem { objectName: "colorAddAdjust"; text: qsTr("Adjust"); onTriggered: panel.addAdjustment(panel.menuLevel) }
        PMenuItem { objectName: "colorAddStyle"; text: qsTr("Style…"); onTriggered: panel.openStyleBrowser("add", panel.menuLevel) }
    }
    // The Custom Groups: pick one to show, or make one from the selection.
    PMenu {
        id: groupMenu
        objectName: "colorGroupMenu"
        Instantiator {
            model: panel.allGroups
            onObjectAdded: (index, object) => groupMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => groupMenu.removeItem(object)
            delegate: PMenuItem {
                required property var modelData
                text: modelData.name + (panel.clipGroups.includes(modelData.id) ? "  •" : "")
                checkable: true
                bullet: true
                checked: panel.shownGroup === modelData.id
                onTriggered: panel.showGroup(modelData.id)
            }
        }
        PMenuSeparator {}
        PMenuItem {
            objectName: "colorGroupNew"
            text: qsTr("New Custom Group from Selection")
            enabled: timeline.selection.length > 0 || panel.clipTargetId > 0
            onTriggered: {
                const ids = timeline.selection.filter(id => timeline.clipIsVideo(id))
                const g = timeline.addColorGroup("", ids.length ? ids : [panel.clipTargetId])
                if (g > 0)
                    panel.showGroup(g)
            }
        }
        PMenuItem {
            text: qsTr("Add Selection to %1").arg(panel.groupName)
            enabled: panel.shownGroup > 0 && timeline.selection.length > 0
            onTriggered: timeline.addToColorGroups([panel.shownGroup], timeline.selection)
        }
        PMenuItem {
            text: qsTr("Remove Selection from %1").arg(panel.groupName)
            enabled: panel.shownGroup > 0 && timeline.selection.length > 0
            onTriggered: timeline.removeFromColorGroup(panel.shownGroup, timeline.selection)
        }
        PMenuItem {
            text: qsTr("Rename %1…").arg(panel.groupName)
            enabled: panel.shownGroup > 0
            onTriggered: prompt.ask(qsTr("Rename Group"), panel.groupName, (name) => timeline.renameColorGroup(panel.shownGroup, name))
        }
        PMenuItem {
            text: qsTr("Delete %1").arg(panel.groupName)
            enabled: panel.shownGroup > 0
            onTriggered: { timeline.removeColorGroup(panel.shownGroup); panel.groupId = 0; panel.scope = "clip" }
        }
    }
    PMenu {
        id: maskMenu
        Instantiator {
            model: panel.masks
            onObjectAdded: (index, object) => maskMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => maskMenu.removeItem(object)
            delegate: PMenuItem {
                required property var modelData
                text: modelData.name
                checkable: true
                bullet: true
                checked: Ui.maskClip === panel.targetId && Ui.maskEffect === modelData.index
                onTriggered: {
                    if (panel.scope === "clip")
                        timeline.selectIds([panel.targetId])
                    Ui.pickMask(panel.targetId, modelData.index)
                }
            }
        }
        PMenuSeparator {}
        PMenuItem {
            text: qsTr("Delete Mask")
            enabled: Ui.maskClip === panel.targetId && panel.masks.some(m => m.index === Ui.maskEffect)
            onTriggered: { timeline.removeEffect(panel.targetId, Ui.maskEffect); Ui.pickMask(0, -1) }
        }
    }

    Text {
        visible: panel.scope === "clip" && panel.clipTargetId <= 0
        anchors.centerIn: groupsView
        text: qsTr("Select a video clip, or park the playhead over one, to grade it.")
        color: Style.textFaint
        font.pixelSize: Style.body
    }

    // A Style operation's modules.
    StyleView {
        id: styleViewItem
        objectName: "styleView"
        anchors { left: parent.left; right: sideButtons.left; top: scopes.bottom; bottom: parent.bottom; topMargin: 10; leftMargin: 14; bottomMargin: 6 }
        visible: panel.styleCurrent
        targetId: panel.targetId
        op: panel.styleCurrent ? panel.current : null
        onBrowse: (mode) => panel.openStyleBrowser(mode, panel.scope)
    }
    readonly property alias styleView: styleViewItem
    function openStyleBrowser(mode, which) {
        styleBrowser.x = Math.max(0, (width - styleBrowser.width) / 2)
        styleBrowser.y = Math.max(0, height - styleBrowser.height - 8)
        styleBrowser.openFor(mode, which)
    }
    StyleBrowser { id: styleBrowser }
    readonly property alias styleBrowser: styleBrowser

    // The three groups of dials.
    Flickable {
        id: groupsView
        anchors { left: parent.left; right: sideButtons.left; top: scopes.bottom; bottom: parent.bottom; topMargin: 12; leftMargin: 10 }
        visible: !panel.styleCurrent
        // Layout: Wrapping (tall panels) flows the groups down; Centered
        // (wide) keeps one row in the middle; Automatic picks by shape.
        readonly property bool wrapping: prefs.colorControlsLayout === "wrap"
                                         || (prefs.colorControlsLayout === "auto" && height > width * 0.75)
        contentWidth: groups.childrenRect.width
        contentHeight: groups.childrenRect.height
        flickableDirection: wrapping ? Flickable.VerticalFlick : Flickable.HorizontalFlick
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        interactive: wrapping ? contentHeight > height : contentWidth > width
        Flow {
            id: groups
            objectName: "colorGroups"
            width: groupsView.wrapping ? groupsView.width : 100000
            x: !groupsView.wrapping && childrenRect.width < groupsView.width ? Math.round((groupsView.width - childrenRect.width) / 2) : 0
            spacing: 18
            opacity: panel.canEdit ? 1 : 0.4
            enabled: panel.canEdit

            // Color & Contrast.
            Group {
                title: qsTr("Color & Contrast")
                groupId: "contrast"
                on: panel.value("lumOn", 1) >= 0.5 || panel.value("chromaOn", 1) >= 0.5
                onToggled: { const next = on ? 0 : 1; panel.setMany({ lumOn: next, chromaOn: next }, next ? qsTr("Show Color & Contrast") : qsTr("Hide Color & Contrast")) }
                onReset: panel.resetKeys(panel.contrastKeys, qsTr("Reset Color & Contrast"))
                Row {
                    spacing: 8
                    ColorDial { label: qsTr("Contrast"); baseKey: "contrast"; key: "contrast" + panel.range; from: 0; to: 2; neutral: 1; glyph: "halfCircle"
                                secondKey: panel.range === "" ? "pivot" : ""; secondLabel: qsTr("Pivot") }
                    ColorDial { label: qsTr("Exposure"); baseKey: "exposure"; key: "exposure" + panel.range; from: panel.range === "" ? -4 : -2; to: -from; neutral: 0; glyph: "sun"
                                secondKey: panel.range === "" ? "black" : ""; secondLabel: qsTr("Black") }
                    ColorDial {
                        label: qsTr("Temperature"); baseKey: "temperature"; key: "temperature" + panel.range; from: -1; to: 1; neutral: 0; ring: "temperature"; glyph: "dot"
                        IconButton {
                            objectName: "colorTemperatureDropper"
                            x: 2; y: -4
                            width: 18; height: 18
                            icon: "eyedropper"
                            iconSize: 12
                            checked: panel.dropperOn("colorPanel:temperature")
                            tip: qsTr("Pick something that should be neutral in the Program Monitor")
                            onClicked: panel.toggleDropper("colorPanel:temperature")
                        }
                    }
                    BalanceDial {}
                    ColorDial { label: qsTr("Saturation"); baseKey: "saturation"; key: "saturation" + panel.range; from: 0; to: 2; neutral: 1; ring: "hue"; glyph: "halfCircle" }
                }
                // Whole picture, Shadows, Highlights; + adds Midtones.
                Row {
                    anchors.horizontalCenter: parent.horizontalCenter
                    spacing: 6
                    Repeater {
                        model: [{ id: "", icon: "globe", tip: qsTr("The whole picture") }, { id: "S", icon: "halfCircle", tip: qsTr("Shadows") },
                                { id: "M", icon: "dot", tip: qsTr("Midtones") }, { id: "H", icon: "sun", tip: qsTr("Highlights") }]
                        IconButton {
                            required property var modelData
                            objectName: "colorRange_" + (modelData.id || "all")
                            visible: modelData.id !== "M" || panel.showMidtones
                            width: 24; height: 22
                            icon: modelData.icon
                            iconSize: 14
                            checked: panel.range === modelData.id
                            tip: modelData.tip
                            onClicked: panel.range = modelData.id
                            Rectangle { visible: parent.checked; anchors { bottom: parent.bottom; horizontalCenter: parent.horizontalCenter } width: 14; height: 2; radius: 1; color: Style.strong }
                        }
                    }
                    IconButton {
                        objectName: "colorZoneAnalyze"
                        visible: panel.range !== ""
                        width: 24; height: 22
                        icon: "wave"
                        iconSize: 12
                        checked: panel.zonePending
                        tip: qsTr("Analyze Zones from the frame (Shadows end at %1, Highlights start at %2)")
                                 .arg(Math.round(panel.value("zoneShadow", 0.5) * 100) + "%").arg(Math.round(panel.value("zoneHighlight", 0.5) * 100) + "%")
                        onClicked: panel.analyzeZones()
                    }
                    IconButton {
                        objectName: "colorRange_more"
                        visible: !panel.showMidtones
                        width: 24; height: 22
                        icon: "plus"
                        iconSize: 12
                        tip: qsTr("Midtones")
                        onClicked: { panel.showMidtones = true; panel.range = "M" }
                    }
                }
            }
            Rectangle { width: 1; height: 120; color: Style.line }

            // Color Shift: one swatch's colors at a time.
            Group {
                title: qsTr("Color Shift")
                groupId: "shift"
                on: panel.value("shiftOn", 1) >= 0.5
                onToggled: panel.set("shiftOn", on ? 0 : 1)
                onReset: panel.resetKeys(panel.shiftKeys.concat([1, 2, 3, 4, 5, 6, 7, 8].map(n => "shiftWidth" + n),
                                                                 [1, 2, 3, 4, 5, 6, 7, 8].map(n => "shiftHue" + n), ["shiftCount"]), qsTr("Reset Color Shift"))
                Row {
                    spacing: 8
                    ColorDial { label: qsTr("Sat Shift"); baseKey: "satShift"; key: "satShift" + panel.slot; from: -1; to: 1; neutral: 0; ring: "swatch"; glyph: "more"
                                secondKey: "shiftWidth" + panel.slot; secondLabel: qsTr("Range"); secondFrom: 10; secondTo: 120; secondNeutral: 40 }
                    ColorDial { label: qsTr("Hue Shift"); baseKey: "hueShift"; key: "hueShift" + panel.slot; from: -90; to: 90; neutral: 0; ring: "swatch"; glyph: "more"
                                secondKey: "shiftWidth" + panel.slot; secondLabel: qsTr("Range"); secondFrom: 10; secondTo: 120; secondNeutral: 40 }
                    ColorDial { label: qsTr("Lum Shift"); baseKey: "lumShift"; key: "lumShift" + panel.slot; from: -1; to: 1; neutral: 0; ring: "swatch"; glyph: "more"
                                secondKey: "shiftWidth" + panel.slot; secondLabel: qsTr("Range"); secondFrom: 10; secondTo: 120; secondNeutral: 40 }
                }
                Row {
                    anchors.horizontalCenter: parent.horizontalCenter
                    spacing: 7
                    Repeater {
                        model: panel.slotCount
                        Item {
                            required property int index
                            readonly property int number: index + 1
                            objectName: "colorSwatch_" + number
                            width: 18; height: 22
                            Rectangle {
                                anchors.horizontalCenter: parent.horizontalCenter
                                y: 2
                                width: 16; height: 16; radius: 8
                                color: panel.hueColor(panel.swatchHue(parent.number))
                                border.color: swatchMouse.containsMouse ? Style.strong : "#00000000"
                            }
                            Rectangle {
                                visible: panel.slot === parent.number
                                anchors { bottom: parent.bottom; horizontalCenter: parent.horizontalCenter }
                                width: 14; height: 2; radius: 1; color: Style.strong
                            }
                            MouseArea { id: swatchMouse; anchors.fill: parent; hoverEnabled: true; onClicked: panel.slot = parent.number }
                        }
                    }
                    IconButton {
                        objectName: "colorShiftDropper"
                        width: 22; height: 22
                        icon: "eyedropper"
                        iconSize: 13
                        checked: panel.dropperOn("colorPanel:shift")
                        tip: qsTr("Pick the color this swatch shifts in the Program Monitor")
                        onClicked: panel.toggleDropper("colorPanel:shift")
                    }
                    IconButton {
                        objectName: "colorShiftAdd"
                        width: 22; height: 22
                        icon: "plus"
                        iconSize: 12
                        enabled: panel.slotCount < 8
                        tip: qsTr("Add a color")
                        onClicked: { const next = panel.slotCount + 1; panel.set("shiftCount", next); panel.slot = next }
                    }
                }
            }
            Rectangle { width: 1; height: 120; color: Style.line }

            // Detail.
            Group {
                title: qsTr("Detail")
                groupId: "detail"
                on: panel.value("detailOn", 1) >= 0.5
                onToggled: panel.set("detailOn", on ? 0 : 1)
                onReset: panel.resetKeys(panel.detailKeys.concat(["textureRadius", "textureThreshold", "sharpRadius", "sharpThreshold"]), qsTr("Reset Detail"))
                Row {
                    spacing: 8
                    visible: !prefs.colorDetailSliders
                    ColorDial { label: qsTr("Texture"); baseKey: "texture"; key: "texture"; from: -1; to: 1; neutral: 0; glyph: "grid"
                                secondKey: "textureThreshold"; secondLabel: qsTr("Threshold"); secondFrom: 0; secondTo: 1; secondNeutral: 0 }
                    ColorDial { label: qsTr("Sharpness"); baseKey: "sharpness"; key: "sharpness"; from: -1; to: 1; neutral: 0; glyph: "play"
                                secondKey: "sharpThreshold"; secondLabel: qsTr("Threshold"); secondFrom: 0; secondTo: 1; secondNeutral: 0 }
                }
                // Slider mode, with the advanced Amount, Radius and Threshold.
                Column {
                    visible: prefs.colorDetailSliders
                    spacing: 2
                    Repeater {
                        model: prefs.colorDetailSliders ? [
                            { key: "texture", label: qsTr("Texture"), from: -1, to: 1, neutral: 0 },
                            { key: "textureRadius", label: qsTr("Radius"), from: 1, to: 20, neutral: 4 },
                            { key: "textureThreshold", label: qsTr("Threshold"), from: 0, to: 1, neutral: 0 },
                            { key: "sharpness", label: qsTr("Sharpness"), from: -1, to: 1, neutral: 0 },
                            { key: "sharpRadius", label: qsTr("Radius"), from: 0.5, to: 5, neutral: 1 },
                            { key: "sharpThreshold", label: qsTr("Threshold"), from: 0, to: 1, neutral: 0 }] : []
                        Row {
                            required property var modelData
                            spacing: 6
                            Text { width: 62; anchors.verticalCenter: parent.verticalCenter; text: parent.modelData.label; color: Style.textDim; font.pixelSize: Style.small; elide: Text.ElideRight }
                            PSlider {
                                objectName: "colorDetailSlider_" + parent.modelData.key
                                width: 110
                                from: parent.modelData.from; to: parent.modelData.to
                                resetValue: parent.modelData.neutral
                                value: panel.value(parent.modelData.key, parent.modelData.neutral)
                                onMoved: panel.set(parent.modelData.key, Math.round(value * 1000) / 1000)
                            }
                        }
                    }
                }
                Row {
                    anchors.horizontalCenter: parent.horizontalCenter
                    spacing: 32
                    IconButton {
                        objectName: "colorDetailSliderMode"
                        width: 24; height: 22
                        icon: "sliders"
                        iconSize: 13
                        checked: prefs.colorDetailSliders
                        tip: prefs.colorDetailSliders ? qsTr("Show as dials") : qsTr("Show as sliders, with Radius and Threshold")
                        onClicked: prefs.set("colorDetailSliders", !prefs.colorDetailSliders)
                    }
                }
            }
        }
    }

    // The Adjustment as a whole: on or off, reset, Effect Controls, help.
    Column {
        id: sideButtons
        anchors { right: parent.right; top: parent.top; rightMargin: 8; topMargin: 10 }
        spacing: 6
        IconButton {
            objectName: "colorAdjustmentOn"
            icon: panel.current && !panel.current.enabled ? "eyeOff" : "eye"
            iconSize: 15
            enabled: panel.current !== null
            tip: qsTr("Turn the Adjustment on or off")
            onClicked: timeline.setColorOperationsEnabled(panel.targetId, panel.pickedOrCurrent(), !panel.current.enabled)
        }
        IconButton {
            objectName: "colorAdjustmentReset"
            icon: "resetArrow"
            iconSize: 15
            enabled: panel.current !== null
            tip: qsTr("Reset the Adjustment")
            onClicked: timeline.resetColorOperations(panel.targetId, panel.pickedOrCurrent())
        }
        IconButton {
            icon: "wrench"
            iconSize: 14
            tip: qsTr("Show the Adjustment in Effect Controls")
            onClicked: {
                if (panel.scope === "clip" && panel.clipTargetId > 0)
                    timeline.selectIds([panel.clipTargetId])
                Ui.showPanel("effectControls")
            }
        }
        IconButton {
            objectName: "colorOptionsButton"
            icon: "sliders"
            iconSize: 14
            checked: controlOptions.opened
            tip: qsTr("Color Control Options")
            onClicked: controlOptions.opened ? controlOptions.close() : controlOptions.open()
        }
        IconButton {
            icon: "help"
            iconSize: 14
            tip: qsTr("Click a dial to latch it, move the pointer (up and down for its value, left and right for the second one), then click or press Return. Or hold and drag. Alt slows it, Shift keeps to one axis, arrows nudge. Double-click resets. The mask tools in the Tools panel limit the chosen Adjustment to part of the picture.")
        }
    }

    // While a dial is latched the pointer drives it anywhere over the
    // panel; a click accepts.
    MouseArea {
        id: latchArea
        objectName: "colorLatchArea"
        anchors.fill: parent
        z: 100
        visible: panel.latched !== null
        hoverEnabled: true
        cursorShape: Qt.SizeAllCursor
        MoveCursor {}
        onPositionChanged: (e) => {
            const d = panel.latched
            if (!d)
                return
            if (!panel.latchStarted) {
                panel.latchStart = Qt.point(e.x, e.y)
                panel.latchValue = d.value
                panel.latchSecond = d.secondValue
                panel.latchStarted = true
                return
            }
            d.adjust(e.x - panel.latchStart.x, e.y - panel.latchStart.y, e.modifiers, panel.latchValue, panel.latchSecond)
        }
        onClicked: panel.acceptLatch()
        // The second click of a double-click on a dial lands here (its first
        // click latched it): the dial resets, as double-clicking it says.
        onDoubleClicked: (e) => {
            const d = panel.latched
            if (!d)
                return
            const p = d.mapFromItem(latchArea, e.x, e.y)
            panel.acceptLatch()
            if (p.x >= 0 && p.y >= 0 && p.x <= d.width && p.y <= d.height && typeof d.reset === "function")
                d.reset()
        }
    }
    Item {
        id: latchKeys
        Keys.onPressed: (e) => {
            const d = panel.latched
            if (!d)
                return
            const big = (e.modifiers & Qt.ShiftModifier) !== 0
            if (e.key === Qt.Key_Up) d.nudge(0, 1, big)
            else if (e.key === Qt.Key_Down) d.nudge(0, -1, big)
            else if (e.key === Qt.Key_Right) d.nudge(1, 0, big)
            else if (e.key === Qt.Key_Left) d.nudge(-1, 0, big)
            else if (e.key === Qt.Key_Alt || e.key === Qt.Key_Shift || e.key === Qt.Key_Control)
                return
            else
                panel.acceptLatch() // Return, Enter, Escape or any other key
            panel.latchStarted = false // the pointer goes on from the nudged values
            e.accepted = true
        }
        onActiveFocusChanged: if (!activeFocus) panel.acceptLatch()
    }

    // Color Control Options: how dials answer the pointer and the arrows.
    Popup {
        id: controlOptions
        objectName: "colorControlOptions"
        width: 300
        padding: 12
        background: Rectangle { color: Style.menu; radius: Style.menuRadius; border.color: Style.menuRim }
        x: Math.max(0, panel.width - width - 40)
        y: 10
        margins: 8
        // About twenty rows: under the Program Monitor the panel is short,
        // so the popup keeps inside the window and scrolls.
        Flickable {
            width: parent.width
            implicitHeight: optionsColumn.implicitHeight
            height: Math.min(optionsColumn.implicitHeight, Math.max(120, (panel.Window.height || 800) - 140))
            contentHeight: optionsColumn.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: PScrollBar {}
            Column {
                id: optionsColumn
                spacing: 8
                width: parent.width
                Text { text: qsTr("Color Controls"); color: Style.strong; font.pixelSize: Style.body; font.bold: true }
                PCheckBox { objectName: "colorOptLabels"; text: qsTr("Show Labels"); checked: prefs.colorShowLabels; onToggled: prefs.set("colorShowLabels", checked) }
                Row {
                    spacing: 8
                    Text { width: 90; anchors.verticalCenter: parent.verticalCenter; text: qsTr("Layout"); color: Style.text; font.pixelSize: Style.body }
                    PComboBox {
                        objectName: "colorOptLayout"
                        width: 170
                        textRole: "text"
                        model: [{ text: qsTr("Automatically Choose"), value: "auto" }, { text: qsTr("Wrapping (tall)"), value: "wrap" }, { text: qsTr("Centered (wide)"), value: "center" }]
                        currentIndex: Math.max(0, ["auto", "wrap", "center"].indexOf(prefs.colorControlsLayout))
                        onActivated: (i) => prefs.set("colorControlsLayout", ["auto", "wrap", "center"][i])
                    }
                }
                Text { text: qsTr("Color Control Options"); color: Style.strong; font.pixelSize: Style.body; font.bold: true }
                PCheckBox { objectName: "colorOptLink"; text: qsTr("Link Horizontal and Vertical Sensitivity"); checked: prefs.colorLinkSensitivity; onToggled: prefs.set("colorLinkSensitivity", checked) }
                Repeater {
                    model: [{ key: "colorSensitivity", label: qsTr("Sensitivity"), from: 25, to: 400 },
                            { key: "colorSensitivityH", label: qsTr("Horizontal"), from: 25, to: 400 },
                            { key: "colorStability", label: qsTr("Directional Stability"), from: 0, to: 20 },
                            { key: "colorFineMultiplier", label: qsTr("Modifier Slows By"), from: 2, to: 20 },
                            { key: "colorNudge", label: qsTr("Nudge (%)"), from: 0.1, to: 10 },
                            { key: "colorShiftNudge", label: qsTr("Shift Nudge (%)"), from: 1, to: 50 }]
                    Row {
                        required property var modelData
                        spacing: 8
                        enabled: modelData.key !== "colorSensitivityH" || !prefs.colorLinkSensitivity
                        opacity: enabled ? 1 : 0.4
                        Text { width: 120; anchors.verticalCenter: parent.verticalCenter; text: parent.modelData.label; color: Style.text; font.pixelSize: Style.small }
                        PSlider {
                            objectName: "colorOpt_" + parent.modelData.key
                            width: 110
                            from: parent.modelData.from; to: parent.modelData.to
                            value: prefs[parent.modelData.key]
                            onMoved: prefs.set(parent.modelData.key, Math.round(value * 10) / 10)
                        }
                        Text { anchors.verticalCenter: parent.verticalCenter; text: Number(prefs[parent.modelData.key]).toFixed(parent.modelData.to <= 20 ? 1 : 0); color: Style.textDim; font.pixelSize: Style.small }
                    }
                }
                PCheckBox { objectName: "colorOptLock"; text: qsTr("Lock to Angle or Axis"); checked: prefs.colorLockAxis; onToggled: prefs.set("colorLockAxis", checked) }
                Row {
                    spacing: 8
                    Text { width: 120; anchors.verticalCenter: parent.verticalCenter; text: qsTr("Slow-down Key"); color: Style.text; font.pixelSize: Style.small }
                    PComboBox {
                        objectName: "colorOptFineKey"
                        width: 120
                        model: [qsTr("Alt / Option"), qsTr("Ctrl / Cmd")]
                        currentIndex: prefs.colorFineKey === "ctrl" ? 1 : 0
                        onActivated: (i) => prefs.set("colorFineKey", i === 1 ? "ctrl" : "alt")
                    }
                }
                Text { text: qsTr("Heads-Up Displays"); color: Style.strong; font.pixelSize: Style.body; font.bold: true }
                PCheckBox { objectName: "colorOptHud"; text: qsTr("Show HUDs when using Color Controls"); checked: prefs.colorModeHud; onToggled: prefs.set("colorModeHud", checked) }
                Row {
                    spacing: 8
                    Text { width: 120; anchors.verticalCenter: parent.verticalCenter; text: qsTr("Position"); color: Style.text; font.pixelSize: Style.small }
                    PComboBox {
                        objectName: "colorOptHudAnchor"
                        width: 150
                        model: [qsTr("Anchor to Program Monitor"), qsTr("Freeform"), qsTr("Anchor to Tools Tray")]
                        currentIndex: Math.max(0, ["monitor", "free", "tray"].indexOf(prefs.colorHudAnchor))
                        onActivated: (i) => prefs.set("colorHudAnchor", ["monitor", "free", "tray"][i])
                    }
                }
                Row {
                    spacing: 8
                    Text { width: 120; anchors.verticalCenter: parent.verticalCenter; text: qsTr("Size and Placement"); color: Style.text; font.pixelSize: Style.small }
                    PComboBox {
                        objectName: "colorOptHudSize"
                        width: 92 // "Medium" whole, not elided
                        model: [qsTr("Small"), qsTr("Medium"), qsTr("Large")]
                        currentIndex: Math.max(0, ["small", "medium", "large"].indexOf(prefs.colorHudSize))
                        onActivated: (i) => prefs.set("colorHudSize", ["small", "medium", "large"][i])
                    }
                    PComboBox {
                        objectName: "colorOptHudCorner"
                        width: 112 // "Bottom Right" whole
                        model: [qsTr("Top Left"), qsTr("Top Right"), qsTr("Bottom Left"), qsTr("Bottom Right")]
                        currentIndex: Math.max(0, ["topLeft", "topRight", "bottomLeft", "bottomRight"].indexOf(prefs.colorHudScopeCorner))
                        onActivated: (i) => prefs.set("colorHudScopeCorner", ["topLeft", "topRight", "bottomLeft", "bottomRight"][i])
                    }
                }
                Repeater {
                    model: [{ key: "colorHudScopeOpacity", label: qsTr("Scope Opacity") }, { key: "colorHudOverlay", label: qsTr("Overlay Opacity") },
                            { key: "colorHudSaturation", label: qsTr("Saturation") }]
                    Row {
                        required property var modelData
                        spacing: 8
                        Text { width: 120; anchors.verticalCenter: parent.verticalCenter; text: parent.modelData.label; color: Style.text; font.pixelSize: Style.small }
                        PSlider {
                            objectName: "colorOpt_" + parent.modelData.key
                            width: 110
                            from: 0; to: 1
                            value: prefs[parent.modelData.key]
                            onMoved: prefs.set(parent.modelData.key, Math.round(value * 100) / 100)
                        }
                    }
                }
                PCheckBox { objectName: "colorOptHudNumbers"; text: qsTr("Show number values"); checked: prefs.colorHudNumbers; onToggled: prefs.set("colorHudNumbers", checked) }
                PCheckBox { text: qsTr("Min and Max lines (Waveform, Parade)"); checked: prefs.colorHudMinMax; onToggled: prefs.set("colorHudMinMax", checked) }
                PCheckBox { text: qsTr("Reference White line (HDR)"); checked: prefs.colorHudReferenceWhite; onToggled: prefs.set("colorHudReferenceWhite", checked) }
                PCheckBox { text: qsTr("Hue Angles (Vectorscope)"); checked: prefs.colorHudHueAngles; onToggled: prefs.set("colorHudHueAngles", checked) }
            }
        }
    }

    // ---- Parts ----------------------------------------------------------------------
    // A titled group: its eye and reset down the left, dials and the row
    // under them on the right.
    component Group: Item {
        id: group
        property string title
        property string groupId
        property bool on: true
        signal toggled()
        signal reset()
        default property alias content: body.data
        width: 30 + body.width
        height: 140
        Text { text: group.title; color: Style.textDim; font.pixelSize: Style.small }
        Column {
            y: 26
            spacing: 4
            IconButton {
                objectName: "colorGroupOn_" + group.groupId
                width: 22; height: 22
                icon: group.on ? "eye" : "eyeOff"
                iconSize: 14
                tip: qsTr("Turn %1 on or off").arg(group.title)
                onClicked: group.toggled()
            }
            IconButton {
                objectName: "colorGroupReset_" + group.groupId
                width: 22; height: 22
                icon: "resetArrow"
                iconSize: 14
                tip: qsTr("Reset %1").arg(group.title)
                onClicked: group.reset()
            }
        }
        Column {
            id: body
            x: 30
            y: 20
            spacing: 4
            opacity: group.on ? 1 : 0.45
        }
    }

    // A dial, a latching 2D control as in Color Mode: click once to latch
    // and move the pointer (vertical is the main value, horizontal the
    // second one, such as Contrast's pivot), click again or press Return or
    // Escape to accept; or hold and drag without latching. Alt (the
    // options' modifier) slows it, Shift keeps to one axis, arrows nudge a
    // latched dial. Wheel turns it, double-click resets both values.
    component ColorDial: Item {
        id: dial
        property string label
        property string baseKey
        property string key
        property real from: -1
        property real to: 1
        property real neutral: 0
        // The horizontal value, when there is one.
        property string secondKey: ""
        property string secondLabel: ""
        property real secondFrom: -1
        property real secondTo: 1
        property real secondNeutral: 0
        readonly property real secondValue: secondKey ? panel.value(secondKey, secondNeutral) : 0
        readonly property bool latched: panel.latched === dial
        property string ring: "gray" // gray, temperature, hue, swatch
        property string glyph
        readonly property real value: panel.value(key, neutral)
        readonly property real fraction: Math.max(0, Math.min(1, (value - from) / Math.max(1e-6, to - from)))
        objectName: "colorDial_" + baseKey
        Component.onCompleted: { if (key !== "" && label !== "") panel.hudLabels[key] = label; if (secondKey !== "" && secondLabel !== "") panel.hudLabels[secondKey] = secondLabel }
        // A dial to screen readers; Tab reaches it, Up/Down turn it a
        // hundredth of its range (Shift a thousandth), Left/Right the second
        // value.
        activeFocusOnTab: true
        Accessible.role: Accessible.Dial
        Accessible.name: label
        Accessible.description: value.toFixed(2)
        Keys.onUpPressed: (e) => turn(value + (to - from) / ((e.modifiers & Qt.ShiftModifier) ? 1000 : 100))
        Keys.onDownPressed: (e) => turn(value - (to - from) / ((e.modifiers & Qt.ShiftModifier) ? 1000 : 100))
        Keys.onRightPressed: (e) => { if (secondKey) panel.set(secondKey, clampSecond(secondValue + (secondTo - secondFrom) / ((e.modifiers & Qt.ShiftModifier) ? 1000 : 100))) }
        Keys.onLeftPressed: (e) => { if (secondKey) panel.set(secondKey, clampSecond(secondValue - (secondTo - secondFrom) / ((e.modifiers & Qt.ShiftModifier) ? 1000 : 100))) }
        width: 66
        height: 74
        function turn(v) { panel.set(key, Math.round(Math.max(from, Math.min(to, v)) * 1000) / 1000) }
        function clampSecond(v) { return Math.round(Math.max(secondFrom, Math.min(secondTo, v)) * 1000) / 1000 }
        // Both values from a pointer offset since the drag or latch began.
        function adjust(dx, dy, modifiers, startValue, startSecond) {
            const d = panel.dragDelta(dx, dy, modifiers, secondKey !== "")
            const v = Math.round(Math.max(from, Math.min(to, startValue - d.y * (to - from))) * 1000) / 1000
            if (!secondKey) {
                panel.set(key, v)
                return
            }
            const map = {}
            map[key] = v
            map[secondKey] = clampSecond(startSecond + d.x * (secondTo - secondFrom))
            panel.setMany(map, label)
        }
        // Arrow keys on a latched dial: Up/Down the main value, Left/Right
        // the second (or the main one when there's no second).
        function nudge(dx, dy, big) {
            const step = (big ? prefs.colorShiftNudge : prefs.colorNudge) / 100
            if (dy !== 0 || !secondKey) {
                turn(value + (dy !== 0 ? dy : dx) * step * (to - from))
                return
            }
            panel.set(secondKey, clampSecond(secondValue + dx * step * (secondTo - secondFrom)))
        }
        function reset() {
            if (!secondKey) {
                turn(neutral)
                return
            }
            const map = {}
            map[key] = neutral
            map[secondKey] = secondNeutral
            panel.setMany(map, qsTr("Reset %1").arg(label))
        }

        Item {
            id: face
            width: 46; height: 46
            anchors.horizontalCenter: parent.horizontalCenter
            y: 4
            Shape {
                anchors.fill: parent
                // Smooth edges from the curve renderer, not a 4x multisampled
                // offscreen layer per 46 px disc.
                preferredRendererType: Shape.CurveRenderer
                visible: dial.ring !== "gray"
                ShapePath {
                    strokeColor: "transparent"
                    fillGradient: ConicalGradient {
                        centerX: 23; centerY: 23
                        angle: 90
                        GradientStop { position: 0.000; color: dial.ring === "temperature" ? "#e0a040" : dial.ring === "swatch" ? panel.hueColor(panel.swatchHue(panel.slot)) : Qt.hsva(0.0, 0.7, 0.85, 1) }
                        GradientStop { position: 0.250; color: dial.ring === "temperature" ? "#9aa0a8" : dial.ring === "swatch" ? Qt.darker(panel.hueColor(panel.swatchHue(panel.slot)), 1.6) : Qt.hsva(0.25, 0.7, 0.85, 1) }
                        GradientStop { position: 0.500; color: dial.ring === "temperature" ? "#4a88e0" : dial.ring === "swatch" ? panel.hueColor(panel.swatchHue(panel.slot)) : Qt.hsva(0.5, 0.7, 0.85, 1) }
                        GradientStop { position: 0.750; color: dial.ring === "temperature" ? "#9aa0a8" : dial.ring === "swatch" ? Qt.darker(panel.hueColor(panel.swatchHue(panel.slot)), 1.6) : Qt.hsva(0.75, 0.7, 0.85, 1) }
                        GradientStop { position: 1.000; color: dial.ring === "temperature" ? "#e0a040" : dial.ring === "swatch" ? panel.hueColor(panel.swatchHue(panel.slot)) : Qt.hsva(1.0, 0.7, 0.85, 1) }
                    }
                    PathAngleArc { centerX: 23; centerY: 23; radiusX: 23; radiusY: 23; startAngle: 0; sweepAngle: 360 }
                }
            }
            Rectangle {
                visible: dial.ring === "gray"
                anchors.fill: parent
                radius: width / 2
                color: Style.gray(0.42)
            }
            Rectangle {
                anchors.centerIn: parent
                width: 38; height: 38; radius: 19
                color: dialMouse.pressed || dial.latched ? Style.gray(0.22) : Style.gray(0.17)
                border.color: dial.latched ? Style.accent : dialMouse.containsMouse ? Style.gray(0.6) : Style.gray(0.1)
                border.width: dial.latched ? 2 : 1
                Icon { anchors.centerIn: parent; name: dial.glyph; size: 15; color: Style.text }
            }
            // Where the value sits: a mark on the ring, neutral at the top.
            Rectangle {
                readonly property real angle: (-135 + 270 * dial.fraction) * Math.PI / 180
                width: 5; height: 5; radius: 2.5
                color: "white"
                border.color: Style.keyEdge
                x: 23 + 20.5 * Math.sin(angle) - 2.5
                y: 23 - 20.5 * Math.cos(angle) - 2.5
            }
            // The second value: a tick across the bottom of the face.
            Rectangle {
                visible: dial.secondKey !== ""
                readonly property real f: Math.max(0, Math.min(1, (dial.secondValue - dial.secondFrom) / Math.max(1e-6, dial.secondTo - dial.secondFrom)))
                width: 3; height: 6; radius: 1
                color: dial.secondValue !== dial.secondNeutral ? "white" : Style.textDim
                x: 23 - 12 + 24 * f - 1.5
                y: 36
            }
            MouseArea {
                id: dialMouse
                anchors.fill: parent
                hoverEnabled: true
                preventStealing: true
                cursorShape: dial.secondKey ? Qt.SizeAllCursor : Qt.SizeVerCursor
                property point start
                property real startValue
                property real startSecond
                property bool moved: false
                property bool wasLatched: false
                property bool menuPress: false
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onPressed: (e) => {
                    menuPress = e.button === Qt.RightButton
                    if (menuPress) {
                        panel.acceptLatch()
                        panel.openValueMenu(dial.label, [dial.key].concat(dial.secondKey ? [dial.secondKey] : []), dial)
                        return
                    }
                    wasLatched = dial.latched
                    if (panel.latched && !wasLatched)
                        panel.acceptLatch()
                    start = Qt.point(e.x, e.y); startValue = dial.value; startSecond = dial.secondValue; moved = false
                    timeline.beginGesture()
                }
                onPositionChanged: (e) => {
                    if (!pressed || wasLatched)
                        return
                    if (!moved && Math.hypot(e.x - start.x, e.y - start.y) < 3)
                        return
                    moved = true
                    dial.adjust(e.x - start.x, e.y - start.y, e.modifiers, startValue, startSecond)
                }
                onReleased: {
                    if (menuPress)
                        return
                    timeline.endGesture()
                    // A click without moving latches; a click on the latched dial accepts.
                    if (wasLatched)
                        panel.acceptLatch()
                    else if (!moved)
                        panel.latch(dial)
                }
                onDoubleClicked: { panel.acceptLatch(); dial.reset() }
                // One percent of the range per wheel notch (120 units), however
                // finely a trackpad slices it; a sideways scroll goes on to
                // the groups row behind.
                property real wheelRest: 0
                onWheel: (w) => {
                    if (Math.abs(w.angleDelta.x) > Math.abs(w.angleDelta.y)) {
                        w.accepted = false
                        return
                    }
                    wheelRest += w.angleDelta.y
                    const steps = wheelRest > 0 ? Math.floor(wheelRest / 120) : Math.ceil(wheelRest / 120)
                    if (steps !== 0) {
                        wheelRest -= steps * 120
                        dial.turn(dial.value + steps * (dial.to - dial.from) / 100)
                    }
                }
            }
        }
        Text {
            anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom }
            visible: prefs.colorShowLabels || dialMouse.pressed || dialMouse.containsMouse || dial.latched
            text: dialMouse.pressed || dialMouse.containsMouse || dial.latched
                  ? Number(dial.value).toFixed(Math.abs(dial.to) >= 10 ? 1 : 2)
                    + (dial.secondKey ? "  " + Number(dial.secondValue).toFixed(Math.abs(dial.secondTo) >= 10 ? 0 : 2) : "")
                  : dial.label
            color: dialMouse.pressed || dial.latched ? Style.strong : Style.text
            font.pixelSize: Style.small
        }
    }

    // Balance: a puck to drag about the wheel, toward the hue to push the
    // picture to; double-click centers it.
    component BalanceDial: Item {
        id: balance
        readonly property string keyX: "balanceX" + panel.range
        readonly property string keyY: "balanceY" + panel.range
        readonly property real bx: panel.value(keyX, 0)
        readonly property real by: panel.value(keyY, 0)
        objectName: "colorDial_balance"
        width: 66
        height: 74
        function move(x, y) {
            const d = Math.hypot(x, y)
            if (d > 1) { x /= d; y /= d }
            const map = {}
            map[keyX] = Math.round(x * 1000) / 1000
            map[keyY] = Math.round(y * 1000) / 1000
            panel.setMany(map, qsTr("Balance"))
        }
        // The dial interface (as ColorDial's), so the puck follows Color
        // Control Options (fine key, sensitivity, stability, lock to axis),
        // latches on a click, and nudges with the arrows.
        readonly property real value: bx
        readonly property real secondValue: by
        readonly property string key: keyX
        readonly property bool latched: panel.latched === balance
        function adjust(dx, dy, modifiers, startValue, startSecond) {
            // dragDelta gives a range per 240 px; the puck keeps its own
            // 60 px to the rim at the default sensitivity.
            const d = panel.dragDelta(dx, dy, modifiers, true)
            move(startValue + d.x * 4, startSecond - d.y * 4)
        }
        function nudge(dx, dy, big) {
            const step = (big ? prefs.colorShiftNudge : prefs.colorNudge) / 100 * 2
            move(bx + dx * step, by + dy * step)
        }
        function reset() { move(0, 0) }
        Item {
            width: 46; height: 46
            anchors.horizontalCenter: parent.horizontalCenter
            y: 4
            Shape {
                anchors.fill: parent
                // Smooth edges from the curve renderer, not a 4x multisampled
                // offscreen layer per 46 px disc.
                preferredRendererType: Shape.CurveRenderer
                ShapePath {
                    strokeColor: "transparent"
                    // Red to the right, going counterclockwise as the sums do.
                    fillGradient: ConicalGradient {
                        centerX: 23; centerY: 23
                        angle: 0
                        GradientStop { position: 0.000; color: Qt.hsva(0.0, 0.7, 0.85, 1) }
                        GradientStop { position: 0.167; color: Qt.hsva(0.167, 0.7, 0.85, 1) }
                        GradientStop { position: 0.333; color: Qt.hsva(0.333, 0.7, 0.85, 1) }
                        GradientStop { position: 0.500; color: Qt.hsva(0.5, 0.7, 0.85, 1) }
                        GradientStop { position: 0.667; color: Qt.hsva(0.667, 0.7, 0.85, 1) }
                        GradientStop { position: 0.833; color: Qt.hsva(0.833, 0.7, 0.85, 1) }
                        GradientStop { position: 1.000; color: Qt.hsva(1.0, 0.7, 0.85, 1) }
                    }
                    PathAngleArc { centerX: 23; centerY: 23; radiusX: 23; radiusY: 23; startAngle: 0; sweepAngle: 360 }
                }
            }
            Rectangle {
                anchors.centerIn: parent
                width: 38; height: 38; radius: 19
                color: Style.gray(0.17)
                border.color: balanceMouse.containsMouse ? Style.gray(0.6) : Style.gray(0.1)
            }
            Rectangle {
                width: 7; height: 7; radius: 3.5
                color: balance.bx !== 0 || balance.by !== 0 ? "white" : Style.textDim
                border.color: Style.keyEdge
                x: 23 + 15 * balance.bx - 3.5
                y: 23 - 15 * balance.by - 3.5
            }
            MouseArea {
                id: balanceMouse
                anchors.fill: parent
                hoverEnabled: true
                preventStealing: true
                cursorShape: Qt.SizeAllCursor
                MoveCursor {}
                property point start
                property point startValue
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onPressed: (e) => {
                    if (e.button === Qt.RightButton) {
                        panel.openValueMenu(qsTr("Balance"), [balance.keyX, balance.keyY], balance)
                        return
                    }
                    wasLatched = balance.latched
                    if (wasLatched)
                        panel.acceptLatch()
                    start = Qt.point(e.x, e.y); startValue = Qt.point(balance.bx, balance.by); moved = false
                    // One drag, one undo step (as ColorDial).
                    if (!inGesture) {
                        inGesture = true
                        timeline.beginGesture()
                    }
                }
                property bool inGesture: false
                property bool moved: false
                property bool wasLatched: false
                function endDrag() {
                    if (inGesture) {
                        inGesture = false
                        timeline.endGesture()
                    }
                }
                onReleased: (e) => {
                    endDrag()
                    // A click without moving latches it, as the other dials.
                    if (e.button === Qt.LeftButton && !moved && !wasLatched)
                        panel.latch(balance)
                }
                onCanceled: endDrag()
                Component.onDestruction: endDrag()
                onPositionChanged: (e) => {
                    if (!pressed || (pressedButtons & Qt.RightButton))
                        return
                    if (!moved && Math.hypot(e.x - start.x, e.y - start.y) < 3)
                        return
                    moved = true
                    balance.adjust(e.x - start.x, e.y - start.y, e.modifiers, startValue.x, startValue.y)
                }
                onDoubleClicked: balance.move(0, 0)
            }
        }
        Text {
            anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom }
            text: balanceMouse.pressed || balanceMouse.containsMouse ? balance.bx.toFixed(2) + ", " + balance.by.toFixed(2) : qsTr("Balance")
            color: balanceMouse.pressed ? Style.strong : Style.text
            font.pixelSize: Style.small
        }
    }
}

