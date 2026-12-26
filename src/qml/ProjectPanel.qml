import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import A1Edit

// The Project panel: bins, sequences and imported media as a sortable list,
// thumbnails in a grid, or a freeform canvas where I place tiles anywhere.
// Double-click opens media in the Source monitor, sequences in the Timeline
// and bins in place; drag items into a sequence or a bin; right-click for
// the item menu.
Item {
    id: bin
    // "list", "icon" or "freeform", as Premiere's three views.
    property string viewMode: "icon"
    readonly property bool listMode: viewMode === "list"
    // The list's top in 200 px steps: the tiles read it to know they're
    // near the view without re-checking at every pixel of a scroll.
    readonly property real tilesTop: Math.floor(list.contentY / 200) * 200
    readonly property bool freeformMode: viewMode === "freeform"
    property real tileWidth: 150
    property string filter: ""
    property var menuItem: null
    // The bin being shown (0 is the project's root), and which bins are
    // expanded in the list view.
    property int currentBin: rootBin
    // A bin opened in its own tab or window shows that bin ("bin:<id>"
    // panel); 0 is the Project panel itself.
    property int rootBin: 0
    readonly property string panelId: rootBin > 0 ? "bin:" + rootBin : "project"
    property var expanded: ({})
    property var selected: []
    // The selection as a set, so each tile and row checks itself in O(1)
    // rather than searching the whole selection on every change.
    readonly property var selectedSet: { const m = {}; for (const k of selected) m[k] = true; return m }
    property string anchorKey: ""
    property string renamingKey: ""
    property string sortKey: "name"
    property bool sortAscending: true
    // The item the keyboard is on (the last one picked or moved to).
    property string cursorKey: ""
    // An open search bin (its id), shown in place of the bin's contents.
    property int searchBin: 0
    // A field being edited in the List view: {key, column}.
    property var editCell: null

    // ---- View settings, saved with the project (EditorOps.projectView) ----
    readonly property var view: { mediaPool.viewStateRevision; return mediaPool.viewState("projectPanel") || ({}) }
    function setView(key, value) {
        const next = Object.assign({}, mediaPool.viewState("projectPanel") || ({}))
        next[key] = value
        mediaPool.setViewState("projectPanel", next)
    }
    readonly property bool thumbnails: view.thumbnails !== false
    readonly property bool hoverScrub: view.hoverScrub !== false
    // Thumbnail controls (Frame Step, Shuttle, In, Out) under a tile's
    // picture: on the tile last touched, or with this on, the one hovered.
    readonly property bool thumbControlsAll: view.thumbControlsAll === true
    property string touchKey: ""
    function controlsOn(item) { return thumbnails && scrubbable(item) && (touchKey === item.path || (thumbControlsAll && scrubKey === item.path)) }
    readonly property bool previewArea: view.previewArea === true
    // The project's own lock (saved with it), or this session's: opened
    // read-only, or locked by another editor (Preferences > Collaboration).
    readonly property bool readOnly: view.readOnly === true || projectLock.readOnly
    // Icon view order: "list" (the List view's sort) or "user" (as I dragged them).
    readonly property string iconSort: view.iconSort || "list"
    readonly property real fontScale: ({ small: 0.9, medium: 1, large: 1.2, extraLarge: 1.45 })[view.fontSize || "medium"] || 1
    readonly property real rowHeight: Math.round(24 * fontScale)
    readonly property var defaultColumns: ["name", "fps", "duration", "video", "audio"]
    readonly property var columns: view.columns && view.columns.length > 0 ? view.columns : defaultColumns
    // Every List view column: `edit` ones are typed into, `check` ones ticked.
    readonly property var columnDefs: [
        { id: "name", title: qsTr("Name"), width: 160 },
        { id: "label", title: qsTr("Label"), width: 70 },
        { id: "fps", title: qsTr("Frame Rate"), width: 80 },
        { id: "mediaStart", title: qsTr("Media Start"), width: 96, mono: true },
        { id: "mediaEnd", title: qsTr("Media End"), width: 96, mono: true },
        { id: "duration", title: qsTr("Media Duration"), width: 104, mono: true },
        { id: "videoIn", title: qsTr("Video In Point"), width: 96, mono: true },
        { id: "videoOut", title: qsTr("Video Out Point"), width: 96, mono: true },
        { id: "videoDuration", title: qsTr("Video Duration"), width: 96, mono: true },
        { id: "audioIn", title: qsTr("Audio In Point"), width: 96, mono: true },
        { id: "audioOut", title: qsTr("Audio Out Point"), width: 96, mono: true },
        { id: "audioDuration", title: qsTr("Audio Duration"), width: 96, mono: true },
        { id: "video", title: qsTr("Video Info"), width: 130 },
        { id: "audio", title: qsTr("Audio Info"), width: 140 },
        { id: "videoUsage", title: qsTr("Video Usage"), width: 84 },
        { id: "audioUsage", title: qsTr("Audio Usage"), width: 84 },
        { id: "tapeName", title: qsTr("Tape Name"), width: 100, edit: true },
        { id: "description", title: qsTr("Description"), width: 150, edit: true },
        { id: "comment", title: qsTr("Comment"), width: 150, edit: true },
        { id: "logNote", title: qsTr("Log Note"), width: 150, edit: true },
        { id: "status", title: qsTr("Status"), width: 70 },
        { id: "scene", title: qsTr("Scene"), width: 70, edit: true },
        { id: "shot", title: qsTr("Shot"), width: 70, edit: true },
        { id: "client", title: qsTr("Client"), width: 100, edit: true },
        { id: "good", title: qsTr("Good"), width: 50, check: true },
        { id: "mediaType", title: qsTr("Media Type"), width: 90 },
        { id: "filePath", title: qsTr("Media File Path"), width: 240 },
        { id: "proxy", title: qsTr("Proxy"), width: 70 },
        { id: "proxyPath", title: qsTr("Proxy Media File Path"), width: 240 },
        { id: "colorSpace", title: qsTr("Color Space"), width: 110 },
        { id: "captured", title: qsTr("Captured"), width: 70 },
        { id: "captureSettings", title: qsTr("Capture Settings"), width: 120 },
        { id: "offlineProps", title: qsTr("Offline Properties"), width: 140 },
        { id: "subclipStart", title: qsTr("Subclip Start"), width: 96, mono: true },
        { id: "subclipEnd", title: qsTr("Subclip End"), width: 96, mono: true }
    ]
    readonly property var shownColumns: columns.filter(id => id !== "name").map(id => columnDefs.find(c => c.id === id)).filter(c => c !== undefined)
    // Only editable columns need an input layer above ItemMouse. Keep the
    // original offsets so skipped read-only columns still occupy their space.
    readonly property var fieldColumns: {
        const fields = []
        let left = 0
        for (const c of shownColumns) {
            if (c.edit || c.check)
                fields.push(Object.assign({ left: left }, c))
            left += c.width
        }
        return fields
    }
    readonly property real columnsWidth: shownColumns.reduce((w, c) => w + c.width, 0)
    // Typed-in fields per item ({key: {field: text}}), saved with the project.
    readonly property var metadata: { mediaPool.viewStateRevision; return mediaPool.viewState("metadata") || ({}) }
    // What the sort sees of them: edits only re-sort on Refresh Sort, so a
    // row doesn't jump away while I type down a column.
    property var sortedMetadata: ({})
    function setMetadata(key, field, value) {
        if (!editable())
            return
        const all = Object.assign({}, mediaPool.viewState("metadata") || ({}))
        const fields = Object.assign({}, all[key] || ({}))
        if (value === "" || value === false)
            delete fields[field]
        else
            fields[field] = value
        if (Object.keys(fields).length > 0)
            all[key] = fields
        else
            delete all[key]
        mediaPool.setViewState("metadata", all)
    }
    // Poster frames: {key: microseconds into the media}.
    readonly property var posters: { mediaPool.viewStateRevision; return mediaPool.viewState("posterFrames") || ({}) }
    function setPosterFor(key, us) {
        const all = Object.assign({}, mediaPool.viewState("posterFrames") || ({}))
        if (us === null)
            delete all[key]
        else
            all[key] = Math.round(us)
        mediaPool.setViewState("posterFrames", all)
    }
    // Icon view's User Order per bin: {bin: [keys]}.
    readonly property var userOrder: { mediaPool.viewStateRevision; return mediaPool.viewState("projectOrder") || ({}) }
    // Search bins: [{id, name, query, parent}].
    readonly property var searchBins: { mediaPool.viewStateRevision; return mediaPool.viewState("searchBins") || [] }
    // Video/Audio Usage over every sequence, refreshed shortly after edits.
    property var usage: ({})
    // Counting walks every clip of every sequence: only while the panel
    // shows (and once when it next shows after edits made while hidden).
    property bool usageStale: false
    Timer {
        id: usageTimer
        interval: 150
        onTriggered: {
            if (!bin.visible) {
                bin.usageStale = true
                return
            }
            bin.usageStale = false
            bin.usage = clipOps.usageCounts()
        }
    }
    onVisibleChanged: {
        if (!visible)
            return
        if (usageStale)
            usageTimer.restart()
        if (sequenceThumbStale) {
            sequenceThumbStale = false
            sequenceRevision++
        }
        if (mediaThumbStale) {
            mediaThumbStale = false
            mediaThumbRevision++
        }
    }
    Connections {
        target: timeline
        function onStateChanged() { usageTimer.restart() }
        function onSequencesChanged() { usageTimer.restart() }
    }

    // Hover scrub: the tile under the mouse shows the frame under it; I, O
    // and J/K/L work on that clip while the mouse stays there.
    property string scrubKey: ""
    property real scrubUs: 0
    property real shuttle: 0
    readonly property var scrubItem: scrubKey === "" ? null : (rows.find(r => r.item.path === scrubKey) || { item: null }).item
    function scrubbable(item) {
        return !item.isBin && !item.isSequence && !item.isSearchBin && item.hasVideo && !item.isStill && !item.offline && item.durationUs > 0
    }
    function scrubRange(item) { return item.isSubclip ? [item.inUs, item.outUs] : [0, item.durationUs] }
    function hoverAt(item, fraction, overThumb, shift) {
        if (!thumbnails || !(hoverScrub || shift) || !overThumb || !scrubbable(item)) {
            if (scrubKey === item.path)
                hoverEnd(item)
            return
        }
        const range = scrubRange(item)
        scrubKey = item.path
        scrubUs = range[0] + Math.max(0, Math.min(1, fraction)) * (range[1] - range[0])
        shuttle = 0
    }
    function hoverEnd(item) {
        if (scrubKey === item.path && touchKey !== item.path) {
            scrubKey = ""
            shuttle = 0
        }
    }
    Timer {
        interval: 80
        repeat: true
        running: bin.shuttle !== 0 && bin.scrubItem !== null
        onTriggered: {
            const range = bin.scrubRange(bin.scrubItem)
            bin.scrubUs = Math.max(range[0], Math.min(range[1] - 1, bin.scrubUs + bin.shuttle * interval * 1000))
            if (bin.scrubUs <= range[0] || bin.scrubUs >= range[1] - 1)
                bin.shuttle = 0
        }
    }
    // The thumbnail controls. A touched tile keeps its frame until another
    // is touched.
    function touchTile(item) {
        if (!scrubbable(item))
            return
        if (touchKey !== item.path) {
            touchKey = item.path
            scrubKey = item.path
            scrubUs = scrubRange(item)[0]
            shuttle = 0
        }
    }
    function frameUsOf(item) { return 1e6 / (item.fps > 0 ? item.fps : 30) }
    // Frame Step: frames forward (back when negative).
    function thumbStep(item, frames) {
        const range = scrubRange(item)
        shuttle = 0
        scrubKey = item.path
        scrubUs = Math.max(range[0], Math.min(range[1] - frameUsOf(item), scrubUs + frames * frameUsOf(item)))
    }
    // Shuttle: each tap doubles the speed, 1x to 32x; a drag sets it, 1x
    // at the button to 32x five steps of 24 pixels away, left for reverse.
    function thumbShuttleTap() { shuttle = shuttle <= 0 ? 1 : Math.min(32, shuttle * 2) }
    function shuttleForDrag(dx) {
        if (Math.abs(dx) < 6)
            return 0
        return (dx < 0 ? -1 : 1) * Math.min(32, Math.pow(2, Math.floor((Math.abs(dx) - 6) / 24)))
    }
    // In and Out: a tap marks the frame shown; a drag scrubs (`fraction`
    // of the clip across the tile) and marks where it lets go.
    function thumbScrubTo(item, fraction) {
        const range = scrubRange(item)
        shuttle = 0
        scrubKey = item.path
        scrubUs = range[0] + Math.max(0, Math.min(1, fraction)) * (range[1] - range[0] - frameUsOf(item))
    }
    function thumbMark(item, which) {
        scrubKey = item.path
        scrubKeyCommand(which === "in" ? "markers.in" : "markers.out")
    }

    // I, O and J/K/L on the scrubbed clip, by whatever keys they have.
    function scrubKeyCommand(id) {
        const item = scrubItem
        if (!item)
            return false
        const frameUs = 1e6 / (item.fps > 0 ? item.fps : 30)
        if (id === "markers.in" || id === "markers.out") {
            if (item.isSubclip)
                return true
            const media = mediaPool.get(item.path)
            if (id === "markers.in")
                mediaPool.setMarks(item.path, Math.round(scrubUs), media.outUs > scrubUs ? media.outUs : -1)
            else
                mediaPool.setMarks(item.path, media.inUs >= 0 && media.inUs < scrubUs ? media.inUs : -1, Math.round(scrubUs + frameUs))
        } else if (id === "play.shuttleRight") {
            shuttle = shuttle <= 0 ? 1 : Math.min(8, shuttle * 2)
        } else if (id === "play.shuttleLeft") {
            shuttle = shuttle >= 0 ? -1 : Math.max(-8, shuttle * 2)
        } else if (id === "play.shuttleStop") {
            shuttle = 0
        }
        return true
    }

    // A key pressed with the pointer over this panel while it doesn't have
    // the keyboard: I, O and J/K/L go to the clip being hover scrubbed.
    function hoverKey(id) {
        if (scrubItem === null || !visible || renamingKey !== "" || editCell !== null)
            return false
        if (!["markers.in", "markers.out", "play.shuttleLeft", "play.shuttleStop", "play.shuttleRight"].includes(id))
            return false
        return scrubKeyCommand(id)
    }

    // ---- Keyboard ----
    // The panel's own keys (panel.project.*), matched while it has focus.
    readonly property var panelKeys: { keymap.revision; return keymap.prefixMap("panel.project.") }
    function sequenceOf(event) {
        return keymap.sequenceFor(event.key === Qt.Key_Backtab ? Qt.Key_Tab : event.key,
                                  event.key === Qt.Key_Backtab ? (event.modifiers | Qt.ShiftModifier) : event.modifiers)
    }
    // The command a key press means here, or "".
    function keyCommand(event) {
        if (Ui.activePanel !== bin.panelId || renamingKey !== "" || editCell !== null)
            return ""
        const sequence = sequenceOf(event)
        if (scrubItem !== null) {
            const global = keymap.commandFor(sequence)
            if (["markers.in", "markers.out", "play.shuttleLeft", "play.shuttleStop", "play.shuttleRight"].includes(global))
                return global
        }
        const id = panelKeys[sequence] || ""
        // Enter belongs to the app unless I'm typing in a field.
        if (id === "panel.project.nextRow" || id === "panel.project.previousRow")
            return ""
        return id
    }
    Keys.onShortcutOverride: (event) => { if (keyCommand(event) !== "") event.accepted = true }
    Keys.onPressed: (event) => {
        const id = keyCommand(event)
        if (id === "")
            return
        event.accepted = true
        if (id.startsWith("panel."))
            Ui.run(id)
        else
            scrubKeyCommand(id)
    }

    // What the panel.project.* commands (and the poster frame ones) do.
    function command(name) {
        const steps = [100, 130, 160, 200, 240, 280]
        switch (name) {
        case "toggleView": viewMode = listMode ? "icon" : "list"; break
        case "hoverScrub": setView("hoverScrub", !hoverScrub); break
        case "thumbControlsAll": setView("thumbControlsAll", !thumbControlsAll); break
        case "thumbnails": setView("thumbnails", !thumbnails); break
        case "previewArea": setView("previewArea", !previewArea); break
        case "fontSmall": setView("fontSize", "small"); break
        case "fontMedium": setView("fontSize", "medium"); break
        case "fontLarge": setView("fontSize", "large"); break
        case "fontExtraLarge": setView("fontSize", "extraLarge"); break
        case "refreshSort": sortedMetadata = metadata; break
        case "thumbnailNext":
        case "thumbnailPrevious": {
            const up = name === "thumbnailNext"
            const now = freeformMode ? mediaPool.freeformTileSize : tileWidth
            const next = up ? (steps.find(s => s > now + 1) || steps[steps.length - 1])
                            : (steps.slice().reverse().find(s => s < now - 1) || steps[0])
            freeformMode ? mediaPool.freeformTileSize = next : tileWidth = next
            break
        }
        case "zoomIn":
        case "zoomOut": {
            const factor = name === "zoomIn" ? 1.15 : 1 / 1.15
            if (freeformMode)
                mediaPool.freeformTileSize = mediaPool.freeformTileSize * factor
            else
                tileWidth = Math.max(100, Math.min(280, tileWidth * factor))
            break
        }
        case "nextField": case "previousField": {
            const key = cursorKey !== "" ? cursorKey : (selected.length > 0 ? selected[selected.length - 1] : "")
            const fields = editableFields(rows.find(r => r.item.path === key))
            if (fields.length > 0)
                startEdit(key, name === "nextField" ? fields[0] : fields[fields.length - 1])
            break
        }
        case "setPoster": setPoster(); break
        case "clearPoster": {
            const keys = scrubKey !== "" ? [scrubKey] : selected
            for (const key of keys)
                setPosterFor(key, null)
            break
        }
        case "newSearchBin": newSearchBin(); break
        case "readOnly":
            // Read-only for this session (opened so, locked by someone, or
            // with project locking on): the lock file decides, not the project.
            if (projectLock.readOnly && view.readOnly !== true) {
                projectLock.setWritable(true)
                break
            }
            if (projectLock.enabled && view.readOnly !== true && project.path !== "") {
                projectLock.setWritable(false)
                break
            }
            setView("readOnly", !readOnly)
            // Persist both transitions. Otherwise reopening an unlocked
            // project restores the last saved read-only flag.
            if (!projectLock.readOnly && project.path !== "")
                project.saveInBackground()
            break
        default:
            moveCursor(name)
        }
    }
    function editable() {
        if (!readOnly)
            return true
        Ui.toast(qsTr("The project is read-only. Unlock it at the bottom of the Project panel to change it."))
        return false
    }

    // Arrow keys, Home/End and Page Up/Down; with Shift they extend the
    // selection from where it started.
    function gridColumns() {
        if (listMode)
            return 1
        if (freeformMode)
            return canvas.columns
        return tileColumns
    }
    // Icon view's grid, laid out by index (no Flow): each tile knows its
    // place from creation, so only those near the view are filled in.
    readonly property int tileColumns: Math.max(1, Math.floor((list.width - 2 * 6 + 10) / (tileWidth + 10)))
    readonly property real tileHeight: tileWidth * 9 / 16 + 28
    function moveCursor(name) {
        const keys = rows.map(r => r.item.path)
        if (keys.length === 0)
            return
        const extend = name.startsWith("extend")
        let dir = extend ? name.substring(6).toLowerCase() : name
        const cols = gridColumns()
        let at = keys.indexOf(cursorKey !== "" && keys.includes(cursorKey) ? cursorKey : (selected.length > 0 ? selected[selected.length - 1] : ""))
        if (listMode && (dir === "left" || dir === "right")) {
            // The List view's Left and Right fold and unfold bins.
            const row = at >= 0 ? rows[at].item : null
            if (row && row.isBin && !extend) {
                const next = Object.assign({}, expanded)
                next[row.binId] = dir === "right"
                expanded = next
            }
            return
        }
        const tileHeight = freeformMode ? canvas.tile * canvas.cellH : tileWidth * 9 / 16 + 38
        const perPage = listMode ? Math.max(1, Math.floor(list.height / rowHeight))
                                 : Math.max(1, Math.floor((freeformMode ? canvas.height : list.height) / tileHeight)) * cols
        if (at < 0)
            at = dir === "up" || dir === "left" || dir === "end" || dir === "pageup" ? keys.length : -1
        let next = at
        // Freeform: the arrows go to the nearest tile that way on the
        // canvas (by where tiles sit, not the sort order behind them).
        if (freeformMode && at >= 0 && at < keys.length && ["up", "down", "left", "right"].includes(dir)) {
            const from = canvas.placed[keys[at]]
            if (from) {
                let best = -1, bestScore = Infinity
                for (let i = 0; i < keys.length; ++i) {
                    const p = canvas.placed[keys[i]]
                    if (!p || i === at)
                        continue
                    const dx = p.x - from.x, dy = p.y - from.y
                    const ahead = dir === "right" ? dx : dir === "left" ? -dx : dir === "down" ? dy : -dy
                    const side = dir === "left" || dir === "right" ? Math.abs(dy) : Math.abs(dx)
                    if (ahead <= 0)
                        continue
                    const score = ahead + side * 2
                    if (score < bestScore) { bestScore = score; best = i }
                }
                if (best >= 0)
                    next = best
                dir = "done"
            }
        }
        switch (dir) {
        case "up": next = at - cols; break
        case "down": next = at + cols; break
        case "left": next = at - 1; break
        case "right": next = at + 1; break
        case "home": next = 0; break
        case "end": next = keys.length - 1; break
        case "pageUp": next = at - perPage; break
        case "pageDown": next = at + perPage; break
        }
        next = Math.max(0, Math.min(keys.length - 1, next))
        const key = keys[next]
        if (extend && anchorKey !== "" && keys.includes(anchorKey)) {
            const a = keys.indexOf(anchorKey)
            setSelection(keys.slice(Math.min(a, next), Math.max(a, next) + 1))
        } else {
            setSelection([key])
            anchorKey = key
        }
        cursorKey = key
        showRow(next)
    }
    // Scrolls so row `index` is in view.
    function showRow(index) {
        if (freeformMode) {
            const p = canvas.placed[rows[index].item.path]
            if (!p)
                return
            const y = p.y * canvas.tile, h = canvas.tile * 9 / 16 + 28
            if (y < canvas.contentY)
                canvas.contentY = y
            else if (y + h > canvas.contentY + canvas.height)
                canvas.contentY = Math.min(canvas.contentHeight - canvas.height, y + h - canvas.height)
            return
        }
        const cols = gridColumns()
        const h = listMode ? rowHeight : tileWidth * 9 / 16 + 38
        const y = Math.floor(index / cols) * h
        if (y < list.contentY)
            list.contentY = y
        else if (y + h > list.contentY + list.height)
            list.contentY = Math.max(0, Math.min(list.contentHeight - list.height, y + h - list.height))
    }

    // ---- Fields ----
    // What can be typed into for a row, in column order: its name (bins,
    // sequences, subclips and search bins can be renamed) then the shown
    // metadata fields.
    function editableFields(row) {
        if (!row)
            return []
        const item = row.item
        const out = []
        if (item.isBin || item.isSequence || item.isSubclip || item.isSearchBin)
            out.push("name")
        if (listMode && !item.isBin && !item.isSearchBin)
            for (const c of shownColumns)
                if (c.edit)
                    out.push(c.id)
        return out
    }
    function startEdit(key, column) {
        if (!editable())
            return
        if (column === "name") {
            editCell = null
            renamingKey = key
        } else {
            renamingKey = ""
            editCell = { key: key, column: column }
        }
        cursorKey = key
    }
    // Tab / Shift+Tab move along the row's fields, Enter / Shift+Enter to
    // the same field in the next or previous row.
    function moveEdit(key, column, name) {
        renamingKey = ""
        editCell = null
        const index = rows.findIndex(r => r.item.path === key)
        if (index < 0)
            return
        if (name === "nextField" || name === "previousField") {
            const step = name === "nextField" ? 1 : -1
            let i = index
            let fields = editableFields(rows[i])
            let at = fields.indexOf(column) + step
            while (i >= 0 && i < rows.length) {
                if (at >= 0 && at < fields.length) {
                    setSelection([rows[i].item.path])
                    startEdit(rows[i].item.path, fields[at])
                    showRow(i)
                    return
                }
                i += step
                if (i < 0 || i >= rows.length)
                    return
                fields = editableFields(rows[i])
                at = step > 0 ? 0 : fields.length - 1
            }
        } else if (listMode) {
            const step = name === "nextRow" ? 1 : -1
            for (let i = index + step; i >= 0 && i < rows.length; i += step)
                if (editableFields(rows[i]).includes(column)) {
                    setSelection([rows[i].item.path])
                    startEdit(rows[i].item.path, column)
                    showRow(i)
                    return
                }
        }
    }
    // A key press inside a field: the panel's field keys, by the keymap.
    function fieldKey(event, key, column, commit) {
        const id = panelKeys[sequenceOf(event)] || ""
        const name = id.substring("panel.project.".length)
        if (!["nextField", "previousField", "nextRow", "previousRow"].includes(name))
            return
        event.accepted = true
        commit()
        moveEdit(key, column, name)
        if (renamingKey === "" && editCell === null)
            bin.forceActiveFocus()
    }

    // ---- Column values ----
    function frameUs(item) { return 1e6 / (item.fps > 0 ? item.fps : 30) }
    // Set while sorting, so the timecode map is read once per sort, not
    // twice per comparison.
    property var sortingOffsets: null
    function timecodeStart(item) {
        const offsets = sortingOffsets || mediaPool.viewState("timecode") || ({})
        const seconds = offsets[item.mediaPath || item.path]
        return seconds ? seconds * 1e6 : 0
    }
    function tc(item, us) { return mediaPool.formatDuration(Math.max(0, Math.round(us)), item.fps > 0 ? item.fps : 30) }
    function markRange(item) {
        const full = item.durationUs > 0 ? item.durationUs : 0
        const a = item.inUs >= 0 ? item.inUs : 0
        const b = item.outUs > a ? item.outUs : full
        return [a, b]
    }
    function cellValue(item, id) {
        mediaPool.viewStateRevision
        const meta = metadata[item.path] || ({})
        const timed = !item.isBin && !item.isSearchBin && item.durationUs > 0
        switch (id) {
        case "label": return item.label >= 0 && Style.labels[item.label] ? Style.labels[item.label].name : ""
        case "fps": return item.fps > 0 ? (Math.round(item.fps * 100) / 100) + " fps" : ""
        case "mediaStart": return timed ? tc(item, timecodeStart(item)) : ""
        case "mediaEnd": return timed ? tc(item, timecodeStart(item) + item.durationUs - frameUs(item)) : ""
        case "duration": return item.durationText || ""
        case "videoIn": case "audioIn":
            return timed && (id === "videoIn" ? item.hasVideo && !item.isStill : item.hasAudio) ? tc(item, timecodeStart(item) + markRange(item)[0]) : ""
        case "videoOut": case "audioOut":
            return timed && (id === "videoOut" ? item.hasVideo && !item.isStill : item.hasAudio) ? tc(item, timecodeStart(item) + markRange(item)[1] - frameUs(item)) : ""
        case "videoDuration": case "audioDuration": {
            const r = markRange(item)
            return timed && (id === "videoDuration" ? item.hasVideo && !item.isStill : item.hasAudio) ? tc(item, r[1] - r[0]) : ""
        }
        case "video": return item.videoInfo || ""
        case "audio": return item.audioInfo || ""
        case "videoUsage": case "audioUsage": {
            if (item.isBin || item.isSearchBin || item.isSubclip)
                return ""
            const u = usage[item.path]
            return String(u ? (id === "videoUsage" ? u.video : u.audio) : 0)
        }
        case "status": return item.isBin || item.isSearchBin || item.isTextStyle ? "" : item.offline ? qsTr("Offline") : qsTr("Online")
        case "mediaType":
            return item.isBin ? qsTr("Bin") : item.isSearchBin ? qsTr("Search Bin") : item.isTextStyle ? qsTr("Text Style") : item.isSequence ? qsTr("Sequence")
                 : item.isSubclip ? qsTr("Subclip") : item.isStill ? qsTr("Still Image") : item.hasVideo ? qsTr("Movie") : qsTr("Audio")
        case "filePath": return item.isBin || item.isSearchBin || item.isSequence || item.isTextStyle ? "" : (item.mediaPath || item.path)
        case "proxy": { proxies.revision; return item.isBin || item.isSearchBin || item.isSequence || item.isSubclip ? "" : proxies.status(item.path) === "ready" ? qsTr("Attached") : "" }
        case "proxyPath": { proxies.revision; return item.isBin || item.isSearchBin || item.isSequence || item.isSubclip ? "" : proxies.proxyFile(item.path) }
        case "colorSpace": {
            if (item.isBin || item.isSearchBin || item.isSequence || !item.hasVideo)
                return ""
            const forced = mediaPool.colorOverride(item.mediaPath || item.path)
            const log = forced >= 0 ? forced : (mediaPool.logRevision, mediaPool.detectedLog(item.mediaPath || item.path))
            return mediaPool.logName(Math.max(0, log))
        }
        // Media brought in from a file is never captured from tape; an
        // offline file's own spec is what it was logged as.
        case "captured": return item.isBin || item.isSearchBin || item.isSequence || item.isSubclip ? "" : qsTr("No")
        case "captureSettings": return item.isBin || item.isSearchBin || item.isSequence || item.isSubclip ? "" : qsTr("None")
        case "offlineProps": {
            if (!item.offline || item.isBin || item.isSearchBin)
                return ""
            const spec = mediaPool.offlineSpec(item.path)
            const fps = spec.fpsNum > 0 && spec.fpsDen > 0 ? Math.round(spec.fpsNum / spec.fpsDen * 100) / 100 : 0
            return spec.width ? spec.width + "×" + spec.height + (fps ? ", " + fps + " fps" : "") : qsTr("Media Offline")
        }
        case "subclipStart": return item.isSubclip ? tc(item, timecodeStart(item) + item.inUs) : ""
        case "subclipEnd": return item.isSubclip ? tc(item, timecodeStart(item) + item.outUs - frameUs(item)) : ""
        case "good": return meta.good === true
        default: return meta[id] || ""
        }
    }
    // What a column sorts by: numbers for times and counts, text otherwise.
    function sortValue(item, key) {
        switch (key) {
        case "name": return item.name
        case "dateImported": return item.importedAt || 0
        case "dateModified": return item.modifiedAt || 0
        case "type": return item.isSequence ? "Sequence" : item.isStill ? "Still" : item.hasVideo ? (item.hasAudio ? "Video+Audio" : "Video") : item.hasAudio ? "Audio" : "Other"
        case "fps": return item.fps
        case "duration": return item.durationUs
        case "mediaStart": return timecodeStart(item)
        case "mediaEnd": return timecodeStart(item) + item.durationUs
        case "videoIn": case "audioIn": return timecodeStart(item) + markRange(item)[0]
        case "videoOut": case "audioOut": return timecodeStart(item) + markRange(item)[1]
        case "videoDuration": case "audioDuration": return markRange(item)[1] - markRange(item)[0]
        case "videoUsage": case "audioUsage": return parseInt(cellValue(item, key)) || 0
        case "label": return item.label
        case "subclipStart": return item.isSubclip ? item.inUs : -1
        case "subclipEnd": return item.isSubclip ? item.outUs : -1
        }
        const def = columnDefs.find(c => c.id === key)
        if (def && (def.edit || def.check)) {
            const meta = sortedMetadata[item.path] || ({})
            return def.check ? (meta[key] === true ? 1 : 0) : String(meta[key] || "")
        }
        return String(cellValue(item, key))
    }
    onSortKeyChanged: sortedMetadata = metadata

    // ---- Search bins ----
    function newSearchBin() {
        if (!editable())
            return
        const query = searchField.text.trim()
        if (query === "") {
            Ui.toast(qsTr("Type what to look for in the search field, then make a search bin of it."))
            searchField.forceActiveFocus()
            return
        }
        const list = searchBins.slice()
        const id = list.reduce((m, s) => Math.max(m, s.id), 0) + 1
        list.push({ id: id, name: query, query: query, parent: currentBin })
        mediaPool.setViewState("searchBins", list)
        searchField.text = ""
        setSelection(["search:" + id])
        cursorKey = "search:" + id
    }
    // New > Project Shortcut: an item that opens another project.
    property int shortcutRevision: 0
    readonly property var shortcuts: { bin.poolRevision; shortcutRevision; return mediaPool.viewState("projectShortcuts") || [] }
    function newProjectShortcut(path) {
        const list = shortcuts.slice()
        const id = list.reduce((m, s) => Math.max(m, s.id), 0) + 1
        const name = String(path).split("/").pop().replace(/\.a1edit$/i, "")
        list.push({ id: id, name: name, path: String(path) })
        mediaPool.setViewState("projectShortcuts", list)
        ++shortcutRevision
        mediaPool.moveToBin(["shortcut:" + id], currentBin)
        setSelection(["shortcut:" + id])
        return "shortcut:" + id
    }
    function removeShortcut(key) {
        const id = parseInt(key.substring(9))
        mediaPool.setViewState("projectShortcuts", shortcuts.filter(s => s.id !== id))
        ++shortcutRevision
    }
    function describeShortcut(s) {
        const key = "shortcut:" + s.id
        return { isBin: false, isShortcut: true, isSequence: false, sequenceId: 0, path: key, target: s.path, name: s.name,
                 durationText: "", summary: qsTr("Project Shortcut: %1").arg(s.path), hasVideo: false, hasAudio: false,
                 isStill: false, offline: false, fps: 0, videoInfo: "", audioInfo: "", durationUs: -1, inUs: -1, outUs: -1,
                 bin: mediaPool.binOf(key), label: mediaPool.labelOf(key) }
    }
    // Text styles (Graphics Studio > Create Style) live in the bin too:
    // drag one onto a graphic, or open it with graphics selected, to apply.
    function describeStyle(st) {
        const key = "textstyle:" + st.id
        return { isBin: false, isTextStyle: true, styleId: st.id, isSequence: false, sequenceId: 0, path: key, name: st.name,
                 durationText: "", summary: qsTr("Text Style: %1, %2").arg(st.font).arg(Math.round(st.size)),
                 hasVideo: false, hasAudio: false, isStill: false, offline: false, fps: 0, videoInfo: "", audioInfo: "",
                 durationUs: -1, inUs: -1, outUs: -1, bin: mediaPool.binOf(key), label: mediaPool.labelOf(key) }
    }
    // A style applied to every text layer of these graphic clips.
    function applyStyle(styleId, clipIds) {
        let applied = 0
        for (const id of clipIds) {
            const clip = timeline.clip(id)
            const layers = clip && clip.effects ? clip.effects.filter(e => e.type === "text").map(e => e.index) : []
            if (layers.length > 0 && timeline.setLayerTextStyle(id, layers, styleId))
                ++applied
        }
        return applied
    }
    function removeSearchBin(key) {
        const id = parseInt(key.substring(7))
        mediaPool.setViewState("searchBins", searchBins.filter(s => s.id !== id))
        if (searchBin === id)
            searchBin = 0
    }
    // Whether an item matches a search: its name or any field I typed.
    function matches(item, query) {
        const q = query.toLowerCase()
        if (item.name.toLowerCase().indexOf(q) >= 0)
            return true
        const meta = metadata[item.path] || ({})
        return Object.keys(meta).some(k => typeof meta[k] === "string" && meta[k].toLowerCase().indexOf(q) >= 0)
    }

    // ---- Poster frames ----
    // Shift+P: the hover-scrubbed frame, or the Source monitor's frame for
    // the clip it shows.
    function setPoster() {
        if (!editable())
            return
        if (scrubItem !== null) {
            setPosterFor(scrubKey, scrubUs)
            return
        }
        const path = session.sourcePath
        const subclip = selected.find(k => k.startsWith("subclip://") && (allItems.find(i => i.path === k) || {}).mediaPath === path)
        const key = selected.includes(path) || selected.length === 0 ? path : subclip || ""
        if (path === "" || key === "") {
            Ui.toast(qsTr("Hover-scrub a clip, or open it in the Source monitor, to set its poster frame."))
            return
        }
        const fps = mediaPool.get(path).fps || 30
        setPosterFor(key, source.position / fps * 1e6)
    }
    // The frame a tile shows: the scrubbed one, its poster frame, or a
    // second in (a tenth of the way into short clips).
    // Sequences render their own frame (a Multi-Camera Source Sequence as
    // the panel menu's Multi-Camera Thumbnails says); media decode theirs.
    property int sequenceRevision: 0
    property int mediaThumbRevision: 0
    property bool sequenceThumbStale: false
    property bool mediaThumbStale: false
    Timer {
        id: sequenceThumbTimer
        interval: 350
        onTriggered: {
            if (!bin.visible) {
                bin.sequenceThumbStale = true
                return
            }
            bin.sequenceThumbStale = false
            bin.sequenceRevision++
        }
    }
    Timer {
        id: mediaThumbTimer
        interval: 350
        onTriggered: {
            if (!bin.visible) {
                bin.mediaThumbStale = true
                return
            }
            bin.mediaThumbStale = false
            bin.mediaThumbRevision++
        }
    }
    function scheduleSequenceThumbRefresh() {
        if (!bin.visible) {
            bin.sequenceThumbStale = true
            return
        }
        sequenceThumbTimer.restart()
    }
    function scheduleMediaThumbRefresh() {
        if (!bin.visible) {
            bin.mediaThumbStale = true
            return
        }
        mediaThumbTimer.restart()
    }
    Connections {
        target: timeline
        function onStateChanged() { bin.scheduleSequenceThumbRefresh() }
        function onModelReset() { bin.scheduleSequenceThumbRefresh() }
        function onSequencesChanged() { bin.scheduleSequenceThumbRefresh() }
    }
    Connections {
        target: mediaPool
        function onDataChanged() { bin.scheduleMediaThumbRefresh() }
        function onOfflineChanged() { bin.scheduleMediaThumbRefresh() }
    }
    function thumbSource(item, scrubbed) {
        // timeline.sequenceRevision() is a Q_INVOKABLE, not a NOTIFY property:
        // read sequenceRevision purely as a reactive trigger so bindings re-run
        // after timeline edits, without embedding it in the URL (which would
        // invalidate every unchanged sequence's cached thumbnail).
        void sequenceRevision
        if (item.isSequence)
            return "image://seqthumb/" + item.sequenceId + "/" + bin.thumbUs(item, scrubbed) + "/" + (prefs.projectMulticamThumbs || "grid") + "/" + timeline.sequenceRevision(item.sequenceId) + "-" + mediaThumbRevision
        // Source clip (master clip) effects on the tile, when the panel
        // menu's Show Source Clip Effects is on and the media has some.
        const path = item.mediaPath || item.path
        if (prefs.projectSourceEffectThumbs !== false && sequenceRevision >= 0) {
            const fx = timeline.masterEffectsKey(path)
            if (fx !== "")
                return "image://srcfx/" + bin.thumbUs(item, scrubbed) + "/" + fx + "/" + encodeURIComponent(path)
        }
        // Use a keyframe decode ("k") for resting bin thumbnails so importing a
        // long-GOP / high-fps screen recording decodes 1 keyframe instead of 60+ frames.
        const useKeyframe = !scrubbed && posters[item.path] === undefined && !item.isSubclip
        return "image://thumb/" + (useKeyframe ? "k" : "") + bin.thumbUs(item, scrubbed) + "/" + encodeURIComponent(path)
    }
    // scrubbed: the frame under the pointer while hover-scrubbing (only
    // the scrubbed tile asks for it, so the rest don't read scrubKey).
    function thumbUs(item, scrubbed) {
        if (scrubbed && item.path === scrubKey) {
            const step = frameUs(item)
            return Math.round(Math.round(scrubUs / step) * step)
        }
        if (posters[item.path] !== undefined)
            return posters[item.path]
        return item.isStill ? 0 : item.isSubclip ? item.inUs : Math.min(1000000, item.durationUs / 10)
    }

    // Automate to Sequence: the selection as [{path, inUs, outUs}], in the
    // panel's order or the order it was picked.
    function automateItems(selectionOrder) {
        const keys = selectionOrder ? selected : rows.map(r => r.item.path).filter(k => selectedSet[k] === true)
        const out = []
        for (const key of keys) {
            const item = allItems.find(i => i.path === key)
            if (!item || item.isSequence)
                continue
            out.push({ path: item.mediaPath || item.path, inUs: item.inUs, outUs: item.outUs })
        }
        return out
    }
    // Double-click: opens the item; one I was hover-scrubbing opens in the
    // Source monitor at the frame under the mouse.
    function openScrubbed(item, modifiers) {
        const at = scrubKey === item.path ? scrubUs : -1
        openItem(item, modifiers)
        if (at >= 0 && session.sourcePath === (item.mediaPath || item.path))
            source.seek(Math.round(at / 1e6 * (item.fps > 0 ? item.fps : 30)))
    }
    // Icon view User Order: moves the dragged items before `target`.
    function reorder(dragged, target) {
        const keys = rows.filter(r => !r.item.isBin && !r.item.isSearchBin).map(r => r.item.path)
        if (!keys.includes(target) || dragged.includes(target))
            return
        const rest = keys.filter(k => !dragged.includes(k))
        const at = rest.indexOf(target)
        const order = Object.assign({}, userOrder)
        order[currentBin] = rest.slice(0, at).concat(dragged.filter(k => keys.includes(k))).concat(rest.slice(at))
        mediaPool.setViewState("projectOrder", order)
        setView("iconSort", "user")
    }

    function activate() {
        Ui.activePanel = bin.panelId
        if (!searchField.activeFocus)
            bin.forceActiveFocus()
    }
    function openItem(item, modifiers) {
        if (item.isBin) {
            // Preferences > General > Bins: double-click, with Ctrl or with
            // Alt opens in place, in a new tab or in a new window.
            const mods = modifiers || 0
            const how = (mods & Qt.ControlModifier) ? prefs.generalBinOpenCtrl
                      : (mods & Qt.AltModifier) ? prefs.generalBinOpenAlt : prefs.generalBinOpen
            if (how === "tab" || how === "window") {
                Ui.openBinPanel(item.binId, how === "window")
                return
            }
            currentBin = item.binId
            searchBin = 0
            setSelection([])
            return
        }
        if (item.isTextStyle) {
            const n = applyStyle(item.styleId, timeline.selection)
            Ui.toast(n > 0 ? qsTr("Applied “%1” to %n graphic(s)", "", n).arg(item.name) : qsTr("Select graphics in the timeline to apply “%1”").arg(item.name))
            return
        }
        if (item.isShortcut) {
            // Opens the project it points at, after asking about unsaved work.
            const target = item.target
            win.guardUnsaved(() => win.openPath(target))
            return
        }
        if (item.isSearchBin) {
            searchBin = item.searchId
            setSelection([])
            return
        }
        if (item.isSubclip) {
            // Opens on its own stretch of the file.
            mediaPool.setMarks(item.mediaPath, item.inUs, item.outUs)
            session.loadSource(item.mediaPath)
            Ui.activeMonitor = "source"
            Ui.activePanel = "source"
            Ui.showSourceTab()
            return
        }
        if (item.isSequence) {
            timeline.openSequence(item.sequenceId)
            Ui.activePanel = "timeline"
        } else if (prefs.generalBinDoubleClick === "timeline") {
            timeline.placeMedia(item.path, program.position, -1, false, item.inUs, item.outUs)
        } else {
            session.loadSource(item.path)
            Ui.activeMonitor = "source"
            Ui.activePanel = "source"
            Ui.showSourceTab()
        }
    }
    function showMenu(item) {
        menuItem = item
        if (item && !selected.includes(item.path))
            select(item, 0)
        // Its own statement: a line opening with "(" would call select()'s result.
        const menu = item ? (item.isBin ? binMenu : item.isSearchBin ? searchMenu : item.isSequence ? sequenceMenu : mediaMenu) : emptyMenu
        menu.popup()
    }
    function sameSelection(a, b) {
        if (!a || !b || a.length !== b.length)
            return false
        for (let i = 0; i < a.length; ++i)
            if (a[i] !== b[i])
                return false
        return true
    }
    property bool syncingSelection: false
    Connections {
        target: Ui
        function onProjectSelectionChanged() {
            if (bin.syncingSelection)
                return
            const next = Array.isArray(Ui.projectSelection) ? Ui.projectSelection.slice() : []
            if (bin.sameSelection(bin.selected, next))
                return
            bin.selected = next
            if (next.length === 0) {
                bin.anchorKey = ""
                bin.cursorKey = ""
            } else {
                const last = next[next.length - 1]
                if (!next.includes(bin.anchorKey))
                    bin.anchorKey = last
                if (!next.includes(bin.cursorKey))
                    bin.cursorKey = last
            }
        }
    }
    function setSelection(keys) {
        const next = keys ? keys.slice() : []
        selected = next
        syncingSelection = true
        Ui.projectSelection = next
        syncingSelection = false
        const last = next.length > 0 ? next[next.length - 1] : ""
        Ui.selectedMedia = last.startsWith("bin:") || last.startsWith("search:") || last.startsWith("shortcut:") || last.startsWith("textstyle:") ? "" : last
        cursorKey = last
    }
    // modifiers: 0 plain, 1 toggle (Ctrl), 2 range (Shift)
    function select(item, modifiers) {
        if (modifiers === 1) {
            setSelection(selected.includes(item.path) ? selected.filter(k => k !== item.path) : selected.concat([item.path]))
            anchorKey = item.path
        } else if (modifiers === 2 && anchorKey !== "") {
            const keys = rows.map(r => r.item.path)
            const a = keys.indexOf(anchorKey), b = keys.indexOf(item.path)
            if (a >= 0 && b >= 0)
                setSelection(keys.slice(Math.min(a, b), Math.max(a, b) + 1))
        } else {
            setSelection([item.path])
            anchorKey = item.path
        }
    }
    function newBin() {
        if (!editable())
            return 0
        const parent = currentBin
        const id = mediaPool.newBin("", parent)
        const keys = selected.filter(k => !k.startsWith("bin:") || parseInt(k.substring(4)) !== id)
        setSelection(["bin:" + id])
        renamingKey = "bin:" + id
        return id
    }
    // Freeform View > Align to Grid snaps every tile in the bin to the grid;
    // Reset to Grid lays them out again in the current sort order.
    function alignToGrid() {
        canvas.pinAll()
        mediaPool.alignFreeformToGrid(rows.map(r => r.item.path), canvas.cellW, canvas.cellH)
    }
    function resetToGrid() {
        mediaPool.resetFreeformToGrid(rows.map(r => r.item.path), canvas.columns, canvas.cellW, canvas.cellH)
    }
    // Freeform layouts: Save as New Layout keeps where every tile sits and
    // the clip size; Restore puts them back; Delete forgets one.
    property int layoutRevision: 0
    readonly property var freeformLayouts: { bin.poolRevision; layoutRevision; return mediaPool.viewState("freeformLayouts") || ({}) }
    readonly property var freeformLayoutNames: Object.keys(freeformLayouts).sort()
    function saveFreeformLayout(name) {
        if (!name)
            return
        canvas.pinAll()
        const all = Object.assign({}, freeformLayouts)
        all[name] = { positions: mediaPool.freeformPositions(), tile: mediaPool.freeformTileSize }
        mediaPool.setViewState("freeformLayouts", all)
        ++layoutRevision
    }
    function restoreFreeformLayout(name) {
        const layout = freeformLayouts[name]
        if (!layout)
            return
        mediaPool.clearFreeformPositions(Object.keys(mediaPool.freeformPositions()))
        mediaPool.setFreeformPositions(layout.positions || {})
        if (layout.tile > 0)
            mediaPool.freeformTileSize = layout.tile
    }
    function deleteFreeformLayout(name) {
        const all = Object.assign({}, freeformLayouts)
        delete all[name]
        mediaPool.setViewState("freeformLayouts", all)
        ++layoutRevision
    }
    // Stack: the selected tiles pile up on the first one, each a little
    // down and to the right; Unstack spreads a pile back onto free cells.
    function stackSelected() {
        const keys = selected.filter(k => canvas.placed[k])
        if (keys.length < 2)
            return
        canvas.pinAll()
        const base = canvas.placed[keys[0]]
        const next = {}
        keys.forEach((k, i) => next[k] = { x: base.x + i * 0.06, y: base.y + i * 0.06 })
        mediaPool.setFreeformPositions(next)
    }
    function unstackSelected() {
        const keys = selected.filter(k => canvas.placed[k])
        if (keys.length === 0)
            return
        canvas.pinAll()
        mediaPool.clearFreeformPositions(keys)
        canvas.pinAll()
    }
    // Freeform clip metadata: one column's value under each tile's name.
    readonly property string freeformInfo: { bin.poolRevision; layoutRevision; return mediaPool.viewState("freeformInfo") || "" }
    function setFreeformInfo(id) {
        mediaPool.setViewState("freeformInfo", id)
        ++layoutRevision
    }
    function finishRename(item, text) {
        renamingKey = ""
        if (text.trim() === "" || text === item.name || !editable())
            return
        if (item.isSearchBin)
            mediaPool.setViewState("searchBins", searchBins.map(s => s.id === item.searchId ? Object.assign({}, s, { name: text }) : s))
        else if (item.isBin)
            mediaPool.renameBin(item.binId, text)
        else if (item.isSequence)
            timeline.renameSequence(item.sequenceId, text)
        else if (item.isSubclip)
            mediaPool.renameSubclip(item.path, text)
    }
    function binPath(id) {
        const path = []
        for (let guard = 0; id !== 0 && guard < 100; ++guard) {
            path.unshift({ id: id, name: mediaPool.binName(id) })
            id = mediaPool.binParent(id)
        }
        return path
    }
    // Moves what's being dragged (the selection when the dragged item is in
    // it) into `target`.
    // An item dragged onto the trash button: it (with the rest of the
    // selection, when it's part of it) is cleared, as Delete would.
    function dropOnTrash() {
        const dragged = Ui.dragMedia ? Ui.dragMedia.path : ""
        if (dragged === "" || !editable())
            return
        if (!selected.includes(dragged))
            setSelection([dragged])
        Ui.run("project.removeItem")
    }
    // Items dropped on another project's tab: copied into it (media,
    // subclips, sequences and what they use), and that tab comes forward.
    function copyToTab(tab) {
        const dragged = Ui.dragMedia ? Ui.dragMedia.path : ""
        if (dragged === "")
            return
        const keys = (selected.includes(dragged) ? selected : [dragged]).filter(k => !k.startsWith("search:"))
        const entry = project.openProjects[tab]
        if (!entry || entry.active)
            return
        const count = project.copyItemsToTab(keys, tab, program.position)
        if (count < 0)
            return
        program.seek(entry.playhead || 0)
        Ui.toast(count > 0 ? qsTr("Copied %n item(s) to %1", "", count).arg(entry.displayName)
                           : qsTr("%1 already has those items").arg(entry.displayName))
    }
    function dropInto(target) {
        const dragged = Ui.dragMedia ? Ui.dragMedia.path : ""
        if (dragged === "" || !editable())
            return
        const keys = (selected.includes(dragged) ? selected : [dragged]).filter(k => !k.startsWith("search:"))
        if (mediaPool.moveToBin(keys, target) && target !== currentBin && !expanded[target])
            Ui.toast(qsTr("Moved %n item(s) to %1", "", keys.length).arg(target === 0 ? project.title : mediaPool.binName(target)))
    }

    // Which Label Default (Preferences > Labels) an item falls under.
    function labelKind(item) {
        return item.isBin ? "bin" : item.isSequence ? "sequence" : item.isStill ? "still"
             : item.hasVideo && item.hasAudio ? "movie" : item.hasVideo ? "video" : "audio"
    }
    // Both kinds normalized to one shape for the delegates.
    function describe(data) {
        if (data.fpsNum !== undefined) // a sequence
            return { isBin: false, isSequence: true, sequenceId: data.id, path: data.path, name: data.name, durationText: data.durationText,
                     summary: data.summary, hasVideo: true, hasAudio: true, isStill: false, offline: false,
                     durationUs: data.durationUs, inUs: -1, outUs: -1, fps: data.fps,
                     videoInfo: data.width + " x " + data.height, audioInfo: "48000 Hz - " + qsTr("Stereo"),
                     bin: mediaPool.binOf(data.path), label: mediaPool.labelOf(data.path) }
        return { isBin: false, isSequence: false, sequenceId: 0, path: data.path, name: data.name, durationText: data.durationText,
                 summary: data.summary, hasVideo: data.hasVideo, hasAudio: data.hasAudio, isStill: data.isStill,
                 offline: data.offline, durationUs: data.durationUs, inUs: data.inUs, outUs: data.outUs,
                 fps: data.isStill || !data.hasVideo ? 0 : data.fps, videoInfo: data.videoInfo, audioInfo: data.audioInfo,
                 importedAt: data.importedAt || 0, modifiedAt: data.modifiedAt || 0,
                 bin: data.bin, label: data.label }
    }
    function describeBin(b) {
        return { isBin: true, binId: b.id, path: "bin:" + b.id, name: b.name, bin: b.parent, label: mediaPool.labelOf("bin:" + b.id),
                 isSequence: false, durationText: "", summary: "", hasVideo: false, hasAudio: false, offline: false,
                 fps: 0, videoInfo: "", audioInfo: "", durationUs: -1 }
    }

    // View Hidden: hidden items show (dimmed) instead of dropping out.
    property bool viewHidden: false
    // The pool's revision as the lists read it: at once for an edit, at most
    // five times a second while an import is still probing files (each file
    // probed bumped the revision, and every list was rebuilt for each one).
    property int poolRevision: 0 // set at load (Component.onCompleted)
    function pruneSelection() {
        if (selected.length === 0 || mediaPool.pending > 0)
            return
        const live = {}
        for (const i of allItems) live[i.path] = true
        for (const b of allBins) live[b.path] = true
        for (const s of allSearchBins) live[s.path] = true
        const kept = selected.filter(k => live[k] === true)
        if (kept.length !== selected.length)
            setSelection(kept)
    }
    onPoolRevisionChanged: pruneSelection()
    Connections {
        target: mediaPool
        function onRevisionChanged() {
            if (mediaPool.pending > 0) {
                if (!poolRevisionTimer.running)
                    poolRevisionTimer.start()
            } else {
                poolRevisionTimer.stop()
                bin.poolRevision = mediaPool.revision
            }
        }
        function onPendingChanged() { if (mediaPool.pending === 0) { poolRevisionTimer.stop(); bin.poolRevision = mediaPool.revision } }
    }
    Timer { id: poolRevisionTimer; interval: 60; onTriggered: bin.poolRevision = mediaPool.revision }
    // Built in parts, each from what it reads: an edit that changes a
    // sequence's length rebuilt every media item too (1,000 of them, with
    // the pool's whole item list made again), and KeyedListModel then
    // compared each fresh object deeply; now the media items stay the same
    // objects and compare by identity.
    //
    // Any change to the pool (a label, a rename, each probe of an import)
    // described every item again; an item whose description came out the
    // same keeps its previous object, so the sort cache and KeyedListModel
    // still see it unchanged (relabelling one item compared and re-sorted
    // all 1,000).
    readonly property var describedMemo: ({ map: new Map() })
    function sameItem(a, b) {
        const keys = Object.keys(a)
        if (keys.length !== Object.keys(b).length)
            return false
        for (const k of keys)
            if (a[k] !== b[k])
                return false
        return true
    }
    function markHidden(list) {
        const memo = describedMemo.map
        for (let n = 0; n < list.length; ++n) {
            const i = list[n]
            i.hidden = mediaPool.isHidden(i.path)
            const was = memo.get(i.path)
            if (was && sameItem(was, i))
                list[n] = was
            else
                memo.set(i.path, i)
        }
        return list
    }
    // One binding, so a pool change (which also says organizationChanged,
    // and changes the shortcuts) runs it once: as three, each dependency
    // re-ran it and everything after it (a relabel built the rows 7 times).
    // The media part is made again only when the pool or the shortcuts
    // changed; an edit that changes a sequence's length makes only its part.
    readonly property var itemParts: ({ pool: -1, shortcuts: -1, media: [] })
    readonly property var allItems: {
        const pool = bin.poolRevision, shortcutsSeen = shortcutRevision
        const sequences = timeline.sequences, styles = timeline.textStyles
        const parts = itemParts
        if (parts.pool !== pool || parts.shortcuts !== shortcutsSeen) {
            const list = mediaPool.items().map(describe).concat(mediaPool.subclipList().map(describeSubclip))
                         .concat((mediaPool.viewState("projectShortcuts") || []).map(describeShortcut))
            // Items removed from the pool leave their entries: dropped now
            // and then, not kept for the whole session.
            if (describedMemo.map.size > 2 * list.length + 200)
                describedMemo.map = new Map()
            parts.media = markHidden(list)
            parts.pool = pool
            parts.shortcuts = shortcutsSeen
        }
        const all = markHidden(sequences.map(describe)).concat(parts.media).concat(markHidden(styles.map(describeStyle)))
        return viewHidden ? all : all.filter(i => !i.hidden)
    }
    function hideSelected(hidden) {
        if (!editable())
            return
        mediaPool.setHidden(selected.filter(k => !k.startsWith("bin:") && !k.startsWith("search:")), hidden)
    }
    // A subclip: its own key for bins and labels, the file's path to play.
    function describeSubclip(sub) {
        const media = mediaPool.get(sub.path)
        return { isBin: false, isSequence: false, isSubclip: true, sequenceId: 0, path: sub.key, mediaPath: sub.path,
                 name: sub.name, durationText: mediaPool.formatDuration(sub.outUs - sub.inUs, media.fps || 30),
                 summary: media.summary || "", hasVideo: media.hasVideo === true, hasAudio: media.hasAudio === true,
                 isStill: media.isStill === true, offline: media.offline === true, durationUs: sub.outUs - sub.inUs,
                 inUs: sub.inUs, outUs: sub.outUs, fps: media.fps || 0, videoInfo: media.videoInfo || "",
                 audioInfo: media.audioInfo || "", bin: mediaPool.binOf(sub.key), label: mediaPool.labelOf(sub.key) }
    }
    readonly property var allBins: { bin.poolRevision; return mediaPool.binList().map(describeBin) }
    // How many items and bins each bin holds, counted once per change (each
    // bin tile filtered every item for its own count).
    readonly property var binCounts: {
        const counts = ({})
        for (const i of allItems)
            counts[i.bin] = (counts[i.bin] || 0) + 1
        for (const b of allBins)
            counts[b.bin] = (counts[b.bin] || 0) + 1
        return counts
    }

    function describeSearch(s) {
        return { isBin: false, isSearchBin: true, searchId: s.id, query: s.query, path: "search:" + s.id, name: s.name, bin: s.parent,
                 label: mediaPool.labelOf("search:" + s.id), isSequence: false, durationText: "", summary: "", hasVideo: false,
                 hasAudio: false, offline: false, fps: 0, videoInfo: "", audioInfo: "", durationUs: -1, inUs: -1, outUs: -1 }
    }
    readonly property var allSearchBins: searchBins.map(describeSearch)

    readonly property var collation: ({ numeric: true, sensitivity: "base" })
    readonly property var collator: (typeof Intl !== "undefined" && Intl.Collator) ? new Intl.Collator(undefined, { numeric: true, sensitivity: "base" }) : null
    function cmpStr(a, b) {
        if (a === b) return 0
        return collator ? collator.compare(a, b) : a.localeCompare(b, undefined, collation)
    }
    function compareKeys(x, y, a, b) {
        let d = typeof x === "number" && typeof y === "number" ? x - y
              : cmpStr(String(x), String(y))
        if (d === 0) d = cmpStr(a.name, b.name)
        return sortAscending ? d : -d
    }
    function compare(a, b) { return compareKeys(sortValue(a, sortKey), sortValue(b, sortKey), a, b) }
    // Sorted by the sort column, each item's key worked out once (a sort
    // compares each item about log n times).
    function sortItems(items) {
        const keyed = items.map(item => ({ item: item, key: sortValue(item, sortKey) }))
        keyed.sort((p, q) => compareKeys(p.key, q.key, p.item, q.item))
        return keyed
    }
    // The last sort of each bin's media items (the same objects while the
    // pool is unchanged), by sort column: an edit that changes a sequence's
    // length sorted every item of the bin again (12,000 compares on a
    // 1,000-item bin); now the sequences and text styles alone are sorted
    // and merged in. Only for columns that depend on nothing but the item.
    readonly property var sortMemo: ({})
    readonly property var itemOnlyKeys: ["name", "fps", "duration", "label", "subclipStart", "subclipEnd"]
    function sorted(items, memoKey) {
        sortingOffsets = mediaPool.viewState("timecode") || ({})
        let keyed
        if (memoKey === undefined || !itemOnlyKeys.includes(sortKey)) {
            keyed = sortItems(items)
        } else {
            const fixed = [], moving = []
            for (const item of items)
                (item.isSequence || item.isTextStyle ? moving : fixed).push(item)
            const memo = sortMemo[memoKey]
            let same = memo && memo.sortKey === sortKey && memo.ascending === sortAscending && memo.input.length === fixed.length
            for (let i = 0; same && i < fixed.length; ++i)
                same = memo.input[i] === fixed[i]
            const a = same ? memo.output : sortItems(fixed)
            if (!same)
                sortMemo[memoKey] = { sortKey: sortKey, ascending: sortAscending, input: fixed, output: a }
            // Each of the few moving items finds its place by a binary
            // search (a merge compared it with every item before it).
            const b = sortItems(moving)
            keyed = []
            let i = 0
            for (const p of b) {
                let lo = i, hi = a.length
                while (lo < hi) {
                    const mid = (lo + hi) >> 1
                    if (compareKeys(p.key, a[mid].key, p.item, a[mid].item) <= 0)
                        hi = mid
                    else
                        lo = mid + 1
                }
                while (i < lo)
                    keyed.push(a[i++])
                keyed.push(p)
            }
            while (i < a.length)
                keyed.push(a[i++])
        }
        sortingOffsets = null
        return keyed.map(p => p.item)
    }
    // Icon view in User Order: the order I dragged them into, newcomers
    // after in the sort order.
    function arrange(items, binId) {
        const list = sorted(items, binId)
        if (iconSort !== "user" || !userOrder[binId] || listMode)
            return list
        const order = userOrder[binId]
        const ranks = {}
        order.forEach((k, i) => { if (ranks[k] === undefined) ranks[k] = i })
        const rank = k => ranks[k] !== undefined ? ranks[k] : order.length
        return list.map((item, i) => ({ item: item, i: i, r: rank(item.path) }))
                   .sort((p, q) => (p.r - q.r) || (p.i - q.i))
                   .map(p => p.item)
    }
    // The rows on screen: bins first, then items, walking into expanded
    // bins in the list view. A search (or an open search bin) lists
    // matches from every bin.
    // The status line's count: this bin's own items (not its bins, search
    // bins or the rows of bins opened in the list), so folding one open
    // doesn't change it.
    readonly property int itemCount: rows.filter(r => r.depth === 0 && !r.item.isBin && !r.item.isSearchBin).length
    // Each row's {item, depth} kept while its item is the same object, so
    // KeyedListModel compares the rows an edit didn't touch by identity
    // instead of converting and comparing every one.
    readonly property var rowWrappers: ({ map: new Map() })
    readonly property var rows: {
        const prev = rowWrappers.map, next = new Map()
        const row = (item, depth) => {
            let r = prev.get(item.path)
            if (!r || r.item !== item || r.depth !== depth)
                r = { item: item, depth: depth }
            next.set(item.path, r)
            return r
        }
        const out = []
        try {
        const query = filter !== "" ? filter : searchBin !== 0 ? ((searchBins.find(s => s.id === searchBin) || {}).query || "") : ""
        if (query !== "") {
            const pool = searchBin !== 0 && filter === "" ? allItems : allBins.concat(allSearchBins).concat(allItems)
            for (const b of pool)
                if (matches(b, query))
                    out.push(row(b, 0))
            const folder = i => i.isBin || i.isSearchBin
            out.sort((x, y) => (folder(x.item) === folder(y.item)) ? compare(x.item, y.item) : (folder(x.item) ? -1 : 1))
            return out
        }
        // Pre-index bins and items by parent once per build (O(B + N) instead of O(B * (B + N)), #101).
        const binsByParent = new Map()
        const pushBin = (b) => {
            let list = binsByParent.get(b.bin)
            if (!list) { list = []; binsByParent.set(b.bin, list) }
            list.push(b)
        }
        for (const b of allBins) pushBin(b)
        for (const b of allSearchBins) pushBin(b)
        const itemsByParent = new Map()
        for (const i of allItems) {
            let list = itemsByParent.get(i.bin)
            if (!list) { list = []; itemsByParent.set(i.bin, list) }
            list.push(i)
        }
        const walk = (id, depth) => {
            const bins = (binsByParent.get(id) || []).slice().sort((x, y) => x.name.localeCompare(y.name, undefined, { numeric: true }))
            for (const b of bins) {
                out.push(row(b, depth))
                if (b.isBin && expanded[b.binId] && listMode)
                    walk(b.binId, depth + 1)
            }
            const items = itemsByParent.get(id)
            if (items)
                for (const i of arrange(items, id))
                    out.push(row(i, depth))
        }
        walk(currentBin, 0)
        return out
        } finally {
            rowWrappers.map = next
        }
    }
    // Slice before handing the tiles to C++. Keep overlapping tiles by
    // path while scrolling so their thumbnails and controls survive.
    readonly property int firstTile: Math.max(0, Math.floor((list.contentY - 6) / (tileHeight + 10)) - 2) * tileColumns
    KeyedListModel {
        id: tileModel
        keyProperty: "item.path"
        values: {
            if (bin.viewMode !== "icon")
                return []
            const count = (Math.ceil(list.height / (bin.tileHeight + 10)) + 5) * bin.tileColumns
            return bin.rows.slice(bin.firstTile, bin.firstTile + count)
        }
    }
    // One slot per visible list row plus overscan. A scroll of one row
    // rebinds only the slot leaving the opposite edge. Keep existing slots
    // when the window grows or shrinks by a row.
    readonly property int slotCount: listMode ? Math.min(rows.length, Math.ceil(list.height / rowHeight) + 5) : 0
    readonly property int firstRow: Math.max(0, Math.min(rows.length - slotCount, Math.floor(list.contentY / rowHeight) - 2))
    ListModel {
        id: listSlots
        readonly property int size: bin.slotCount
        onSizeChanged: sync()
        Component.onCompleted: sync()
        function sync() {
            if (count > size)
                remove(size, count - size)
            while (count < size)
                append({ slot: count })
        }
    }
    KeyedListModel { id: freeformModel; keyProperty: "item.path"; values: bin.freeformMode ? bin.rows : [] }
    onCurrentBinChanged: {
        if (currentBin !== 0 && mediaPool.binName(currentBin) === "")
            currentBin = 0
        Ui.projectBin = currentBin
    }
    Connections {
        target: mediaPool
        function onOrganizationChanged() {
            if (bin.currentBin !== 0 && mediaPool.binName(bin.currentBin) === "")
                bin.currentBin = 0
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // #104: Multi-project tab bar (shown whenever 2+ projects are open in tabs).
        Rectangle {
            objectName: "projectTabBar"
            visible: project.openProjects.length > 1
            Layout.fillWidth: true
            Layout.preferredHeight: 24
            color: Style.header
            Row {
                anchors { fill: parent; leftMargin: 4; rightMargin: 4 }
                spacing: 2
                Repeater {
                    model: project.openProjects
                    Rectangle {
                        required property var modelData
                        height: 22
                        y: 2
                        width: Math.min(180, tabLabel.implicitWidth + 30)
                        radius: 3
                        color: modelData.active ? Style.panel : tabMouse.containsMouse || tabDrop.containsDrag ? Style.hover : Style.panelAlt
                        border.width: modelData.active ? 1 : 0
                        border.color: Style.accent
                        Text {
                            id: tabLabel
                            x: 6
                            anchors.verticalCenter: parent.verticalCenter
                            width: parent.width - 24
                            text: ((modelData.active ? project.dirty : modelData.dirty) ? "• " : "") + modelData.displayName
                            color: modelData.active ? Style.strong : Style.textDim
                            font.pixelSize: Style.small
                            elide: Text.ElideRight
                        }
                        MouseArea {
                            id: tabMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            onClicked: {
                                if (!modelData.active) {
                                    const ph = project.switchProjectTab(modelData.index, program.position)
                                    program.seek(ph)
                                }
                            }
                        }
                        IconButton {
                            anchors { right: parent.right; rightMargin: 2; verticalCenter: parent.verticalCenter }
                            icon: "close"; iconSize: 8; implicitWidth: 16; implicitHeight: 16
                            tip: qsTr("Close Project Tab")
                            onClicked: {
                                if (!project.closeProjectTab(modelData.index, false))
                                    closeTabDialog.ask(modelData.index, modelData.displayName)
                            }
                        }
                        PTip { visible: tabMouse.containsMouse && modelData.path !== ""; text: modelData.path }
                        // Project items dragged onto another project's tab
                        // are copied there.
                        DropArea {
                            id: tabDrop
                            objectName: "projectTabDrop" + modelData.index
                            anchors.fill: parent
                            keys: ["a1edit/media"]
                            enabled: !modelData.active
                            onDropped: bin.copyToTab(modelData.index)
                        }
                        Rectangle {
                            anchors.fill: parent
                            radius: 3
                            visible: tabDrop.containsDrag
                            color: "transparent"
                            border.color: Style.accent
                            border.width: 2
                        }
                    }
                }
            }
            Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
        }
        PDialog {
            id: closeTabDialog
            title: qsTr("Unsaved Project Tab")
            width: 340
            property int tabIndex: -1
            property string tabName: ""
            function ask(idx, name) { tabIndex = idx; tabName = name; open() }
            Text {
                width: parent.width
                wrapMode: Text.Wrap
                text: qsTr("Save changes to '%1' before closing this project tab?").arg(closeTabDialog.tabName)
                color: Style.text
            }
            buttons: [
                PButton { text: qsTr("Cancel"); onClicked: closeTabDialog.close() },
                PButton { text: qsTr("Discard"); onClicked: { project.closeProjectTab(closeTabDialog.tabIndex, true); closeTabDialog.close() } },
                PButton {
                    text: qsTr("Save"); primary: true
                    onClicked: {
                        if (closeTabDialog.tabIndex !== project.activeProjectTab)
                            project.switchProjectTab(closeTabDialog.tabIndex, program.position)
                        if (project.save())
                            project.closeProjectTab(project.activeProjectTab, true)
                        closeTabDialog.close()
                    }
                }
            ]
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 6
            Layout.bottomMargin: 4
            spacing: 4
            // Breadcrumbs: the project, then each bin down to the open one.
            // Each is a drop target, so dragging items onto one moves them up.
            Repeater {
                // mediaPool.bins: a rename of the open bin or a parent shows.
                model: (mediaPool.bins, [{ id: 0, name: project.title + ".a1edit" }].concat(bin.binPath(bin.currentBin)))
                RowLayout {
                    required property var modelData
                    required property int index
                    spacing: 4
                    Icon { visible: index > 0; name: "chevronRight"; size: 9; color: Style.textFaint }
                    Text {
                        text: modelData.name
                        color: crumbMouse.containsMouse || crumbDrop.containsDrag ? Style.text : (index === 0 && bin.currentBin === 0) || modelData.id === bin.currentBin ? Style.text : Style.textDim
                        font.pixelSize: Style.small
                        font.underline: crumbDrop.containsDrag || activeFocus
                        elide: Text.ElideMiddle
                        Layout.maximumWidth: 160
                        // Tab reaches each crumb; Space or Enter opens it.
                        activeFocusOnTab: true
                        Accessible.role: Accessible.Link
                        Accessible.name: modelData.name
                        Accessible.onPressAction: { bin.currentBin = modelData.id; bin.searchBin = 0; bin.setSelection([]) }
                        Keys.onSpacePressed: { bin.currentBin = modelData.id; bin.searchBin = 0; bin.setSelection([]) }
                        Keys.onReturnPressed: { bin.currentBin = modelData.id; bin.searchBin = 0; bin.setSelection([]) }
                        MouseArea { id: crumbMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: { bin.currentBin = modelData.id; bin.searchBin = 0; bin.setSelection([]) } }
                        DropArea { id: crumbDrop; anchors.fill: parent; anchors.margins: -4; keys: ["a1edit/media", "a1edit/bin"]; onDropped: bin.dropInto(modelData.id) }
                    }
                }
            }
            // An open search bin sits after the bin it lives in.
            RowLayout {
                visible: bin.searchBin !== 0
                spacing: 4
                Icon { name: "chevronRight"; size: 9; color: Style.textFaint }
                Icon { name: "search"; size: 10; color: Style.textDim }
                Text {
                    text: (bin.searchBins.find(s => s.id === bin.searchBin) || { name: "" }).name
                    color: Style.text
                    font.pixelSize: Style.small
                    elide: Text.ElideMiddle
                    Layout.maximumWidth: 160
                }
            }
            Item { Layout.fillWidth: true }
            Text {
                text: mediaPool.pending > 0 ? qsTr("Importing %1…").arg(mediaPool.pending)
                    : proxies.busy ? qsTr("Building proxy %1%").arg(Math.round(proxies.progress * 100))
                    : bin.selected.length > 1 ? qsTr("%1 of %n items selected", "", bin.itemCount).arg(bin.selected.length)
                    : qsTr("%n items", "", bin.itemCount)
                color: Style.textFaint
                font.pixelSize: Style.small
            }
        }
        // Preview Area (panel menu): the picked item's frame and particulars.
        PreviewArea {
            visible: bin.previewArea
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            Layout.bottomMargin: 6
            Layout.preferredHeight: 84
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 6
            Layout.rightMargin: 6
            spacing: 4
            PSearchField {
                id: searchField
                objectName: "projectSearch"
                Layout.fillWidth: true
                placeholderText: qsTr("Search")
                // A moment after typing stops (or at once when cleared or on
                // Enter): each keystroke rebuilt the list of a big bin.
                onTextChanged: { if (text === "") { filterTimer.stop(); bin.filter = "" } else filterTimer.restart() }
                onAccepted: { filterTimer.stop(); bin.filter = text.toLowerCase() }
                Timer { id: filterTimer; interval: 120; onTriggered: bin.filter = searchField.text.toLowerCase() }
                Keys.onEscapePressed: { text = ""; bin.forceActiveFocus() }
                Connections {
                    target: Ui
                    function onFindRequested() { searchField.forceActiveFocus(); searchField.selectAll() }
                }
            }
            IconButton {
                icon: "search"
                tip: qsTr("Create a search bin from this query")
                enabled: searchField.text.trim() !== ""
                onClicked: bin.newSearchBin()
            }
        }

        // Column headers for the list view; click to sort, again to reverse.
        Rectangle {
            visible: bin.listMode
            Layout.fillWidth: true
            Layout.topMargin: 6
            Layout.preferredHeight: 22
            color: Style.header
            clip: true
            // Right-click a heading for Metadata Display, as in Premiere.
            MouseArea { anchors.fill: parent; acceptedButtons: Qt.RightButton; onClicked: Ui.run("panel.project.metadataDisplay") }
            Row {
                x: 6 - list.contentX
                height: parent.height
                Head { width: list.nameWidth; key: "name"; text: qsTr("Name") }
                Repeater {
                    model: bin.shownColumns
                    Head { required property var modelData; width: modelData.width; key: modelData.id; text: modelData.title }
                }
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: bin.listMode ? 0 : 6

            MouseArea {
                anchors.fill: parent
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onPressed: (event) => {
                    bin.activate()
                    bin.setSelection([])
                    bin.renamingKey = ""
                    if (event.button === Qt.RightButton)
                        bin.showMenu(null)
                }
                onDoubleClicked: Ui.run("file.import")
            }
            // Dropping on empty space files the items in the open bin.
            DropArea {
                anchors.fill: parent
                keys: ["a1edit/media", "a1edit/bin"]
                onDropped: bin.dropInto(bin.currentBin)
            }
            // Files from Finder land in the open bin (a project file opens).
            DropArea {
                anchors.fill: parent
                keys: ["text/uri-list"]
                onEntered: (drag) => drag.accept(Qt.CopyAction)
                onDropped: (drop) => {
                    if (!drop.hasUrls)
                        return
                    drop.accept(Qt.CopyAction)
                    const isProj = u => project.isProjectFile(String(u))
                    const files = drop.urls.filter(u => !isProj(u))
                    if (files.length < drop.urls.length)
                        project.openOrImport(drop.urls.filter(isProj))
                    if (files.length > 0)
                        mediaPool.importFiles(files, bin.currentBin)
                }
            }

            Flickable {
                WheelScroller {}
                // #85: Cmd/Ctrl+Wheel and trackpad Pinch zoom thumbnails smoothly in Icon & List views.
                WheelHandler {
                    acceptedModifiers: Qt.ControlModifier
                    onWheel: (event) => {
                        const dy = event.pixelDelta.y !== 0 ? event.pixelDelta.y : event.angleDelta.y
                        if (dy === 0)
                            return
                        const factor = dy > 0 ? 1.12 : 1 / 1.12
                        bin.tileWidth = Math.max(100, Math.min(280, Math.round(bin.tileWidth * factor)))
                        event.accepted = true
                    }
                }
                PinchHandler {
                    target: null
                    property real startTile: 150
                    onActiveChanged: if (active) startTile = bin.tileWidth
                    onActiveScaleChanged: {
                        if (active)
                            bin.tileWidth = Math.max(100, Math.min(280, Math.round(startTile * activeScale)))
                    }
                }
                id: list
                objectName: "projectList"
                visible: !bin.freeformMode
                anchors.fill: parent
                clip: true
                contentHeight: content.implicitHeight
                contentWidth: bin.listMode ? Math.max(width, nameWidth + bin.columnsWidth + 6) : width
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: PScrollBar {}
                ScrollBar.horizontal: PScrollBar { visible: bin.listMode && list.contentWidth > list.width }
                readonly property real nameWidth: Math.max(160 * bin.fontScale, width - bin.columnsWidth - 6)
                // Empty space between tiles and below the rows: a click
                // clears the selection, a drag draws a marquee over the
                // items it should pick (Shift or Cmd adds to what's picked).
                // Behind the Flow, so the tiles still take their own presses.
                MouseArea {
                    id: listMarquee
                    width: list.contentWidth
                    height: Math.max(list.height, list.contentHeight)
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    preventStealing: true
                    property point from
                    property var base: []
                    property var baseSet: ({})
                    onPressed: (event) => {
                        bin.activate()
                        bin.renamingKey = ""
                        from = Qt.point(event.x, event.y)
                        base = (event.modifiers & (Qt.ControlModifier | Qt.ShiftModifier | Qt.MetaModifier)) ? bin.selected : []
                        baseSet = {}
                        for (const k of base)
                            baseSet[k] = true
                        bin.setSelection(base)
                        if (event.button === Qt.RightButton)
                            bin.showMenu(null)
                    }
                    onPositionChanged: (event) => {
                        if (!(pressedButtons & Qt.LeftButton))
                            return
                        // Past the edge, the list scrolls to follow.
                        if (event.y - list.contentY > list.height - 8)
                            list.contentY = Math.min(list.contentHeight - list.height, list.contentY + 12)
                        else if (event.y - list.contentY < 8)
                            list.contentY = Math.max(0, list.contentY - 12)
                        const x0 = Math.max(0, Math.min(from.x, event.x)), x1 = Math.max(from.x, event.x)
                        const y0 = Math.max(0, Math.min(from.y, event.y)), y1 = Math.max(from.y, event.y)
                        listMarqueeBox.x = x0; listMarqueeBox.y = y0
                        listMarqueeBox.width = x1 - x0; listMarqueeBox.height = y1 - y0
                        listMarqueeBox.visible = true
                        const hits = []
                        // Include rows already scrolled out during a marquee.
                        const pad = content.padding, cols = bin.listMode ? 1 : bin.tileColumns
                        const step = bin.listMode ? bin.rowHeight : bin.tileHeight + 10
                        const first = Math.max(0, Math.floor((y0 - pad) / step)) * cols
                        const end = Math.min(bin.rows.length, Math.ceil((y1 - pad) / step) * cols)
                        const w = bin.listMode ? list.nameWidth : bin.tileWidth
                        const h = bin.listMode ? bin.rowHeight : bin.tileHeight
                        for (let i = first; i < end; ++i) {
                            const left = pad + (i % cols) * (w + 10)
                            const top = pad + Math.floor(i / cols) * step
                            const key = bin.rows[i].item.path
                            if (left < x1 && left + w > x0 && top < y1 && top + h > y0 && !baseSet[key])
                                hits.push(key)
                        }
                        // Only when what's under the box changed: each new
                        // selection re-checks every tile.
                        const next = base.concat(hits)
                        if (next.length !== bin.selected.length || next.some((k, i) => k !== bin.selected[i]))
                            bin.setSelection(next)
                    }
                    onReleased: listMarqueeBox.visible = false
                    onCanceled: listMarqueeBox.visible = false
                    onDoubleClicked: Ui.run("file.import")
                }
                Rectangle {
                    id: listMarqueeBox
                    visible: false
                    z: 10
                    color: Qt.alpha(Style.accent, 0.15)
                    border.color: Style.accent
                }
                Item {
                    id: content
                    // The gutter is padding, not a margin, so a marquee can start in it.
                    readonly property real padding: bin.listMode ? 0 : 6
                    width: bin.listMode ? list.contentWidth : list.width
                    implicitHeight: bin.listMode ? bin.rows.length * bin.rowHeight
                                  : bin.rows.length === 0 ? 0
                                  : 2 * padding + Math.ceil(bin.rows.length / bin.tileColumns) * (bin.tileHeight + 10) - 10
                    Repeater {
                        model: listSlots
                        delegate: rowDelegate
                    }
                    Repeater {
                        model: tileModel
                        delegate: tileDelegate
                    }
                }
            }
            FreeformCanvas { id: canvas; visible: bin.freeformMode; anchors.fill: parent; anchors.margins: 6 }
            Text {
                visible: bin.rows.length === 0
                anchors.centerIn: parent
                width: parent.width - 40
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: bin.filter !== "" || bin.searchBin !== 0 ? qsTr("Nothing matches.")
                    : bin.currentBin !== 0 ? qsTr("This bin is empty. Drag items here, or import into it (Ctrl+I).")
                    : qsTr("Import media to start (Ctrl+I), or drop files here.")
                color: Style.textDim
                font.pixelSize: Style.body
            }
        }

        Rectangle {
            id: projectBottomBar
            readonly property bool twoRow: width < (bin.listMode ? 245 : 330)
            Layout.fillWidth: true
            Layout.preferredHeight: twoRow ? 58 : 30
            color: Style.header
            // Premiere's bin bar: on narrow docks (#110), keep the view
            // selector & size slider on row 1 and wrap actions cleanly onto
            // row 2 so Import, New Bin, New Item and Clear stay reachable.
            ColumnLayout {
                anchors.fill: parent
                anchors.leftMargin: 6
                anchors.rightMargin: 6
                spacing: 0
                RowLayout {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 30
                    spacing: 1
                    IconButton {
                        objectName: "projectLock"
                        readonly property bool lockedByOther: projectLock.lockedBy !== ""
                        icon: bin.readOnly ? "lock" : "pencil"
                        iconSize: 15
                        tint: !bin.readOnly ? Style.ok : lockedByOther || view.readOnly === true ? Style.danger : Style.textDim
                        tip: lockedByOther ? qsTr("Locked by %1: read-only until they close it").arg(projectLock.lockedBy)
                             : bin.readOnly ? qsTr("The project is read-only; click to make it writable")
                             : projectLock.enabled ? qsTr("Open Read/Write as %1; click to make it read-only and let others edit it").arg(projectLock.userName)
                             : qsTr("The project is writable; click to make it read-only")
                        onClicked: bin.command("readOnly")
                    }
                    Item { width: 4; height: 1 }
                    IconButton { segment: true; implicitWidth: 24; implicitHeight: 22; icon: "listView"; iconSize: 15; tip: qsTr("List View"); shortcut: Ui.keyText("project.listView"); checked: bin.listMode; onClicked: bin.viewMode = "list" }
                    IconButton { segment: true; implicitWidth: 24; implicitHeight: 22; icon: "iconView"; iconSize: 15; tip: qsTr("Icon View"); shortcut: Ui.keyText("project.iconView"); checked: bin.viewMode === "icon"; onClicked: bin.viewMode = "icon" }
                    IconButton { segment: true; implicitWidth: 24; implicitHeight: 22; objectName: "freeformButton"; icon: "freeform"; iconSize: 15; tip: qsTr("Freeform View"); checked: bin.freeformMode; onClicked: bin.viewMode = "freeform" }
                    Item { width: 4; height: 1 }
                    PSlider {
                        filled: false
                        handleSize: 11
                        Layout.preferredWidth: projectBottomBar.twoRow ? Math.max(48, Math.min(84, projectBottomBar.width - 150)) : 84
                        Accessible.name: qsTr("Thumbnail size")
                        PTip { visible: parent.hovered; text: qsTr("Thumbnail size") }
                        visible: !bin.listMode
                        from: bin.freeformMode ? 60 : 100
                        to: bin.freeformMode ? 400 : 280
                        // Freeform's clip size belongs to the project, as its layout does.
                        value: bin.freeformMode ? mediaPool.freeformTileSize : bin.tileWidth
                        onMoved: bin.freeformMode ? mediaPool.freeformTileSize = value : bin.tileWidth = value
                    }
                    IconButton {
                        visible: bin.freeformMode
                        icon: "settings"
                        tip: qsTr("Freeform View Options")
                        onClicked: freeformMenu.popup(this, 0, -freeformMenu.implicitHeight)
                    }
                    IconButton {
                        objectName: "projectSortButton"
                        visible: !bin.freeformMode
                        icon: "sortIcon"
                        iconSize: 15
                        tip: qsTr("Sort Project Items")
                        onClicked: sortIconsMenu.popup(this, 0, -sortIconsMenu.implicitHeight)
                    }
                    Item { Layout.fillWidth: true }
                    RowLayout {
                        id: actionButtons
                        spacing: 1
                        parent: projectBottomBar.twoRow ? secondRowSlot : firstRowSlot
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        IconButton { icon: "automate"; iconSize: 15; tip: qsTr("Automate to Sequence"); enabled: Ui.commandEnabled("project.automate"); onClicked: Ui.run("project.automate") }
                        IconButton { icon: "newBin"; iconSize: 15; tip: qsTr("New Bin"); shortcut: Ui.keyText("project.newBin"); onClicked: bin.newBin() }
                        IconButton { icon: "import"; iconSize: 15; tip: qsTr("Import"); shortcut: Ui.keyText("file.import"); onClicked: Ui.run("file.import") }
                        IconButton { icon: "newItem"; iconSize: 15; tip: qsTr("New Item"); onClicked: newItemMenu.popup(this, 0, -newItemMenu.implicitHeight) }
                        // Clear; items and bins dragged onto it are cleared too, as
                        // on Premiere's trash can (it lights while one is over it).
                        IconButton {
                            objectName: "projectTrash"
                            icon: "trashOutline"; iconSize: 15; tip: qsTr("Clear"); shortcut: Ui.keyText("edit.clear")
                            enabled: bin.selected.length > 0 || Ui.dragMedia !== null
                            checked: trashDrop.containsDrag
                            onClicked: Ui.run("project.removeItem")
                            DropArea {
                                id: trashDrop
                                objectName: "projectTrashDrop"
                                enabled: true
                                anchors { fill: parent; margins: -6 }
                                keys: ["a1edit/media", "a1edit/bin"]
                                onDropped: (drop) => { drop.accept(); bin.dropOnTrash() }
                            }
                        }
                    }
                    Item {
                        id: firstRowSlot
                        visible: !projectBottomBar.twoRow
                        Layout.preferredWidth: visible ? actionButtons.implicitWidth : 0
                        Layout.preferredHeight: 28
                    }
                }
                Item {
                    id: secondRowSlot
                    visible: projectBottomBar.twoRow
                    Layout.fillWidth: true
                    Layout.preferredHeight: visible ? 28 : 0
                }
            }
        }
    }

    Connections {
        target: Ui
        function onNewBinRequested() { bin.newBin() }
        function onProjectViewRequested(list) { bin.viewMode = list ? "list" : "icon" }
        function onProjectViewModeRequested(mode) { bin.viewMode = mode }
        function onFreeformArrangeRequested(how) {
            bin.viewMode = "freeform"
            how === "reset" ? bin.resetToGrid() : bin.alignToGrid()
        }
    }
    // Files imported while a bin is open land in it (Main passes this on).
    Component.onCompleted: {
        poolRevision = mediaPool.revision
        Ui.projectBin = currentBin
        sortedMetadata = metadata
        usageTimer.start()
    }

    component Head: Item {
        property string key
        property alias text: label.text
        height: 22
        Text {
            id: label
            anchors.verticalCenter: parent.verticalCenter
            x: 4
            width: parent.width - 18
            elide: Text.ElideRight
            color: bin.sortKey === parent.key ? Style.text : Style.textDim
            font.pixelSize: Style.small
        }
        Icon {
            visible: bin.sortKey === parent.key
            anchors { right: parent.right; rightMargin: 6; verticalCenter: parent.verticalCenter }
            name: bin.sortAscending ? "chevronUp" : "chevronDown"
            size: 8
            color: Style.textDim
        }
        Rectangle { anchors.right: parent.right; width: 1; height: parent.height - 8; anchors.verticalCenter: parent.verticalCenter; color: Style.line }
        MouseArea {
            anchors.fill: parent
            onClicked: {
                if (bin.sortKey === parent.key)
                    bin.sortAscending = !bin.sortAscending
                else {
                    bin.sortKey = parent.key
                    bin.sortAscending = true
                }
            }
        }
    }

    component ItemMouse: MouseArea {
        id: itemMouse
        required property var item
        // On the freeform canvas a drag moves the tiles; it becomes a media
        // drag (to a sequence, another panel) once it leaves the canvas.
        property bool freeform: false
        property point pressPoint
        property string pressedPath: ""
        property bool moved: false
        property bool outside: false
        // A tile: hovering its thumbnail scrubs through the clip.
        property bool tile: false
        hoverEnabled: true
        preventStealing: freeform
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        drag.target: freeform ? null : Ui.dragProxy
        drag.threshold: 6
        onExited: if (tile) bin.hoverEnd(item)
        onPositionChanged: (event) => {
            if (!pressed) {
                if (!freeform)
                    Ui.placeDragProxy(this, event.x, event.y)
                // Over the thumbnail controls the frame stays put.
                if (tile && !(bin.controlsOn(item) && event.y > width * 9 / 16 - 26 && event.y < width * 9 / 16))
                    bin.hoverAt(item, event.x / width, event.y < width * 9 / 16, (event.modifiers & Qt.ShiftModifier) !== 0)
                return
            }
            if (!freeform) {
                Ui.followPointer(this, event.x, event.y)
                return
            }
            if (!(pressedButtons & Qt.LeftButton))
                return
            const p = mapToItem(canvas.contentItem, event.x, event.y)
            const dx = p.x - pressPoint.x, dy = p.y - pressPoint.y
            if (!moved && Math.hypot(dx, dy) < 6)
                return
            moved = true
            const v = mapToItem(canvas, event.x, event.y)
            if (!outside && (v.x < 0 || v.y < 0 || v.x > canvas.width || v.y > canvas.height)) {
                outside = true
                canvas.cancelMove()
                Ui.beginMediaDrag(item, item.isBin ? ["a1edit/bin"] : item.isTextStyle ? ["a1edit/effect"] : ["a1edit/media"])
            }
            if (outside) {
                // Moving the proxy is what sends the drag on to drop targets.
                const q = mapToItem(Ui.dragProxy.parent, event.x, event.y)
                Ui.dragProxy.x = q.x - Ui.dragProxy.width / 2
                Ui.dragProxy.y = q.y - Ui.dragProxy.height / 2
                return
            }
            canvas.moveBy(dx, dy)
        }
        onCanceled: {
            if (outside)
                Ui.cancelMediaDrag()
            canvas.cancelMove()
            moved = outside = false
        }
        onPressed: (event) => {
            pressedPath = item.path
            if (freeform) {
                pressPoint = mapToItem(canvas.contentItem, event.x, event.y)
                moved = outside = false
            }
            bin.activate()
            if (bin.renamingKey !== item.path)
                bin.renamingKey = ""
            const mods = (event.modifiers & Qt.ControlModifier) ? 1 : (event.modifiers & Qt.ShiftModifier) ? 2 : 0
            if (event.button === Qt.RightButton)
                bin.showMenu(item)
            else if (mods !== 0 || !bin.selected.includes(item.path))
                bin.select(item, mods)
            Ui.placeDragProxy(this, event.x, event.y)
        }
        onReleased: (event) => {
            if (freeform && moved) {
                if (outside)
                    Ui.endMediaDrag()
                else
                    canvas.commitMove(event.modifiers & Qt.AltModifier)
                moved = outside = false
                return
            }
            // A plain click inside a multi-selection narrows it, once it's
            // clear the press didn't start a drag.
            if (pressedPath === item.path && !drag.active && event.button === Qt.LeftButton && !(event.modifiers & (Qt.ControlModifier | Qt.ShiftModifier))
                    && bin.selected.length > 1)
                bin.select(item, 0)
        }
        drag.onActiveChanged: {
            if (freeform)
                return
            if (drag.active) {
                Ui.beginMediaDrag(item, item.isBin ? ["a1edit/bin"] : item.isTextStyle ? ["a1edit/effect"] : ["a1edit/media"])
                Ui.followPointer(this, mouseX, mouseY)
            } else
                Ui.endMediaDrag()
        }
        onDoubleClicked: (event) => bin.openScrubbed(item, event.modifiers)
    }

    // The Preview Area: the picked item's frame (hover to scrub, the camera
    // sets the poster frame) and what it is.
    component PreviewArea: Item {
        id: preview
        readonly property var item: {
            const key = bin.selected.length > 0 ? bin.selected[bin.selected.length - 1] : ""
            if (key === "")
                return null
            return bin.allItems.find(i => i.path === key) || bin.allBins.find(b => b.path === key) || bin.allSearchBins.find(s => s.path === key) || null
        }
        Text {
            visible: preview.item === null
            anchors.centerIn: parent
            text: qsTr("Select an item to preview it.")
            color: Style.textFaint
            font.pixelSize: Style.small
        }
        Rectangle {
            id: previewThumb
            visible: preview.item !== null
            width: 128
            height: 72
            radius: Style.radius
            color: Style.thumbBack
            border.color: Style.thumbEdge
            clip: true
            Image {
                id: previewImage
                anchors.fill: parent
                anchors.margins: 1
                visible: preview.item !== null && bin.thumbnails && preview.item.hasVideo && !preview.item.offline
                         && !preview.item.isBin && !preview.item.isSearchBin
                asynchronous: true
                retainWhileLoading: true
                fillMode: Image.PreserveAspectFit
                sourceSize.width: 256
                source: visible && (bin.visible || status === Image.Ready) ? bin.thumbSource(preview.item, true) : ""
            }
            Icon {
                visible: !previewImage.visible && preview.item !== null
                anchors.centerIn: parent
                name: !preview.item ? "film" : preview.item.isBin ? "folder" : preview.item.isSearchBin ? "search" : preview.item.isTextStyle ? "type" : preview.item.isShortcut ? "exportArrow" : preview.item.isSequence ? "sequence" : preview.item.hasVideo ? "film" : "wave"
                size: 26
                color: Style.textDim
            }
            MouseArea {
                anchors.fill: parent
                hoverEnabled: true
                onPositionChanged: (event) => { if (preview.item) bin.hoverAt(preview.item, event.x / width, true, (event.modifiers & Qt.ShiftModifier) !== 0) }
                onExited: if (preview.item) bin.hoverEnd(preview.item)
                onDoubleClicked: if (preview.item) bin.openScrubbed(preview.item)
            }
            IconButton {
                visible: previewImage.visible
                anchors { left: parent.left; bottom: parent.bottom; margins: 2 }
                icon: "camera"
                tip: qsTr("Set Poster Frame (Shift+P)")
                onClicked: Ui.run("project.setPosterFrame")
            }
        }
        Column {
            visible: preview.item !== null
            anchors { left: previewThumb.right; leftMargin: 10; right: parent.right; top: parent.top }
            spacing: 2
            Text { width: parent.width; elide: Text.ElideMiddle; text: preview.item ? preview.item.name : ""; color: Style.text; font.pixelSize: Style.body; font.weight: Font.DemiBold }
            Repeater {
                model: preview.item ? [bin.cellValue(preview.item, "mediaType") + (preview.item.fps > 0 ? ", " + bin.cellValue(preview.item, "fps") : ""),
                                       preview.item.videoInfo, preview.item.durationText, preview.item.audioInfo,
                                       preview.item.isBin || preview.item.isSearchBin || preview.item.isSubclip ? ""
                                           : qsTr("Video Usage: %1, Audio Usage: %2").arg(bin.cellValue(preview.item, "videoUsage")).arg(bin.cellValue(preview.item, "audioUsage"))].filter(t => t)
                                     : []
                Text { required property string modelData; width: parent.width; elide: Text.ElideRight; text: modelData; color: Style.textDim; font.pixelSize: Style.small }
            }
        }
    }

    // A button of the thumbnail controls: tapped, or dragged sideways.
    component ControlButton: Rectangle {
        id: button
        property string name
        property string label
        property bool lit: false
        signal tapped()
        signal dragged(real dx, real fraction)
        signal released(bool dragged)
        objectName: "thumbControl_" + name
        Layout.fillWidth: true
        Layout.fillHeight: true
        radius: 3
        color: lit || pressArea.pressed ? Style.accent : pressArea.containsMouse ? Style.hover : "transparent"
        Text { anchors.centerIn: parent; text: button.label; color: button.lit || pressArea.pressed ? Style.accentText : "white"; font.pixelSize: Style.small; font.bold: true; renderType: Text.NativeRendering }
        Accessible.role: Accessible.Button
        Accessible.name: button.label
        MouseArea {
            id: pressArea
            anchors.fill: parent
            hoverEnabled: true
            preventStealing: true
            property real pressX
            property bool moved
            onPressed: (event) => { pressX = event.x; moved = false }
            onPositionChanged: (event) => {
                if (!pressed) return
                const dx = event.x - pressX
                if (Math.abs(dx) > 4) moved = true
                if (moved) button.dragged(dx, mapToItem(button.parent, event.x, 0).x / Math.max(1, button.parent.width))
            }
            onReleased: { if (!moved) button.tapped(); button.released(moved) }
        }
    }
    // Premiere's thumbnail controls: Frame Step, Shuttle, In and Out. Tap
    // or drag each; the tile's picture follows.
    component ThumbControls: Rectangle {
        id: controls
        required property var item
        radius: 4
        color: Style.badgeBack
        RowLayout {
            anchors.fill: parent
            anchors.margins: 2
            spacing: 2
            ControlButton {
                name: "step"; label: "|▸"
                property real startUs: 0
                onTapped: bin.thumbStep(controls.item, 1)
                // A frame per 8 pixels either way.
                onDragged: (dx) => {
                    if (startUs < 0) startUs = bin.scrubUs
                    bin.scrubUs = startUs
                    bin.thumbStep(controls.item, Math.trunc(dx / 8))
                }
                onReleased: startUs = -1
                Component.onCompleted: startUs = -1
            }
            ControlButton {
                name: "shuttle"; label: bin.shuttle !== 0 && bin.scrubKey === controls.item.path ? Math.abs(bin.shuttle) + "×" : "▸▸"
                lit: bin.shuttle !== 0 && bin.scrubKey === controls.item.path
                onTapped: { bin.scrubKey = controls.item.path; bin.thumbShuttleTap() }
                onDragged: (dx) => { bin.scrubKey = controls.item.path; bin.shuttle = bin.shuttleForDrag(dx) }
                onReleased: (wasDragged) => { if (wasDragged) bin.shuttle = 0 }
            }
            ControlButton {
                name: "in"; label: "{"
                onTapped: bin.thumbMark(controls.item, "in")
                onDragged: (dx, fraction) => bin.thumbScrubTo(controls.item, fraction)
                onReleased: (wasDragged) => { if (wasDragged) bin.thumbMark(controls.item, "in") }
            }
            ControlButton {
                name: "out"; label: "}"
                onTapped: bin.thumbMark(controls.item, "out")
                onDragged: (dx, fraction) => bin.thumbScrubTo(controls.item, fraction)
                onReleased: (wasDragged) => { if (wasDragged) bin.thumbMark(controls.item, "out") }
            }
        }
    }

    component RenameField: PTextField {
        required property var item
        Component.onCompleted: { text = item.name; forceActiveFocus(); selectAll() }
        onAccepted: { bin.finishRename(item, text); bin.forceActiveFocus() }
        onActiveFocusChanged: if (!activeFocus && bin.renamingKey === item.path) bin.finishRename(item, text)
        // Focus back to the bin, so its keys work without a click.
        onEscaped: { bin.renamingKey = ""; bin.forceActiveFocus() }
        Keys.onPressed: (event) => bin.fieldKey(event, item.path, "name", () => bin.finishRename(item, text))
    }
    // A metadata field typed into in the List view.
    component MetaField: PTextField {
        id: metaField
        required property var item
        required property string column
        Component.onCompleted: { text = bin.cellValue(item, column); forceActiveFocus(); selectAll() }
        function commit() {
            if (bin.editCell && bin.editCell.key === item.path && bin.editCell.column === column) {
                const value = text.trim()
                bin.editCell = null
                bin.setMetadata(item.path, column, value)
            }
        }
        onAccepted: { commit(); bin.forceActiveFocus() }
        onActiveFocusChanged: if (!activeFocus) commit()
        onEscaped: { bin.editCell = null; bin.forceActiveFocus() }
        Keys.onPressed: (event) => bin.fieldKey(event, item.path, column, metaField.commit)
    }

    Component { id: tileDelegate; TileCell {} }
    // A tile on the freeform canvas: placed where I left it, and moving
    // with the rest of the selection while I drag.
    Component {
        id: freeformDelegate
        TileCell {
            id: placedCell
            freeform: true
            tileSize: canvas.tile
            readonly property var spot: canvas.placed[item.path] || ({ x: 0, y: 0 })
            x: spot.x * canvas.tile + (chosen ? canvas.dragOffset.x : 0)
            y: spot.y * canvas.tile + (chosen ? canvas.dragOffset.y : 0)
            z: chosen && canvas.moving ? 2 : 1
        }
    }
    component TileCell: Item {
            id: cell
            required property var modelData
            required property int index
            // Icon view's place; the freeform delegate sets its own.
            x: content.padding + ((bin.firstTile + index) % bin.tileColumns) * (tileSize + 10)
            y: content.padding + Math.floor((bin.firstTile + index) / bin.tileColumns) * (bin.tileHeight + 10)
            property real tileSize: bin.tileWidth
            property bool freeform: false
            readonly property var item: modelData.item
            opacity: item.hidden ? 0.45 : 1
            readonly property bool chosen: bin.selectedSet[item.path] === true
            width: tileSize
            height: tileSize * 9 / 16 + 28 + (freeform && bin.freeformInfo !== "" ? 14 : 0)
            // Near the view (a screen's margin, read in 200 px steps): only
            // then is the tile's content made. A big bin built every tile
            // (an image, drop areas, handlers and dozens of bindings each)
            // and asked for every thumbnail, though a screenful shows.
            // A removed row's index turns -1 before its tile goes, which
            // placed it just above the top, "near": a search from 1,000
            // items to 100 filled in 900 tiles only to delete them.
            readonly property bool near: index >= 0 && (freeform
                ? (x + width >= canvas.viewLeft - 400 && x <= canvas.viewLeft + canvas.width + 600
                   && y + height >= canvas.viewTop - 400 && y <= canvas.viewTop + canvas.height + 600)
                : (y + height >= bin.tilesTop - 400 && y <= bin.tilesTop + list.height + 600))
            Loader {
                anchors.fill: parent
                active: cell.near
                sourceComponent: tileContent
            }
            Component {
                id: tileContent
                Item {
                    readonly property string proxyState: { proxies.revision; return cell.item.isSequence || cell.item.isBin || cell.item.isSubclip ? "none" : proxies.status(cell.item.path) }
                    Rectangle {
                        id: thumb
                        // Above the tile's mouse area, so the usage badge can be clicked.
                        z: 1
                        width: parent.width
                        height: parent.width * 9 / 16
                        radius: Style.radius
                        color: cell.item.isBin ? (tileDrop.containsDrag ? Qt.alpha(Style.accent, 0.25) : Style.gray(0.082)) : Style.thumbBack
                        border.width: cell.chosen || tileDrop.containsDrag ? 2 : 1
                        border.color: cell.chosen || tileDrop.containsDrag ? Style.accent : Style.thumbEdge
                        clip: true
                        Image {
                            id: thumbImage
                            anchors.fill: parent
                            anchors.margins: 1
                            visible: bin.thumbnails && cell.item.hasVideo && !cell.item.offline && !cell.item.isSearchBin
                            asynchronous: true
                            // Keeps the last frame up while the next one decodes, so scrubbing doesn't flicker.
                            retainWhileLoading: true
                            fillMode: Image.PreserveAspectFit
                            // Decoded at the tile's size on this screen, in 64 px
                            // steps so tiles of near sizes share cache entries.
                            sourceSize.width: Math.ceil(cell.tileSize * Ui.devicePixelRatio / 64) * 64
                            source: visible && (bin.visible || status === Image.Ready) ? bin.thumbSource(cell.item, false) : ""
                            // Hover scrub: the frame under the pointer, made only on
                            // the scrubbed tile, over the resting thumbnail.
                            Loader {
                                anchors.fill: parent
                                active: thumbImage.visible && bin.visible && bin.scrubKey === cell.item.path
                                sourceComponent: Image {
                                    asynchronous: true
                                    retainWhileLoading: true
                                    fillMode: Image.PreserveAspectFit
                                    sourceSize.width: thumbImage.sourceSize.width
                                    source: bin.thumbSource(cell.item, true)
                                }
                            }
                        }
                        Icon {
                            visible: !thumbImage.visible
                            anchors.centerIn: parent
                            name: cell.item.isBin ? "folder" : cell.item.isSearchBin ? "search" : cell.item.isTextStyle ? "type" : cell.item.isShortcut ? "exportArrow" : cell.item.offline ? "close" : cell.item.isSequence ? "sequence" : cell.item.hasVideo ? "film" : "wave"
                            size: 30
                            color: cell.item.isBin || cell.item.isSearchBin ? Style.binColor : cell.item.offline ? Style.danger : cell.item.isSequence ? Style.sequenceClip
                                 : cell.item.hasVideo ? Style.videoClip : Style.audioClip
                        }
                        Text {
                            visible: cell.item.isBin || cell.item.isSearchBin === true
                            anchors { horizontalCenter: parent.horizontalCenter; top: parent.verticalCenter; topMargin: 20 }
                            width: parent.width - 12
                            horizontalAlignment: Text.AlignHCenter
                            elide: Text.ElideRight
                            text: {
                                if (cell.item.isSearchBin)
                                    return qsTr("Search: %1").arg(cell.item.query)
                                if (!cell.item.isBin)
                                    return ""
                                return qsTr("%n item(s)", "", bin.binCounts[cell.item.binId] || 0)
                            }
                            color: Style.textFaint
                            font.pixelSize: Style.small
                        }
                        // Hover scrub: where the mouse is in the clip, and its In/Out.
                        // Made only on the tile being scrubbed: its playhead reads
                        // the scrub position, which moves with every pointer move.
                        Loader {
                            active: bin.scrubKey === cell.item.path
                            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 1 }
                            height: 4
                            sourceComponent: Rectangle {
                            color: Style.badgeBack
                            readonly property var range: bin.scrubRange(cell.item)
                            readonly property real span: Math.max(1, range[1] - range[0])
                            Rectangle {
                                readonly property var marks: bin.markRange(cell.item)
                                visible: !cell.item.isSubclip && (cell.item.inUs >= 0 || cell.item.outUs > 0)
                                x: (marks[0] - parent.range[0]) / parent.span * parent.width
                                width: Math.max(1, (marks[1] - marks[0]) / parent.span * parent.width)
                                height: parent.height
                                color: Qt.alpha(Style.accent, 0.6)
                            }
                            Rectangle {
                                x: (bin.scrubUs - parent.range[0]) / parent.span * parent.width - 1
                                width: 2
                                height: parent.height
                                color: "white"
                            }
                            }
                        }
                        // How often it's used in sequences; click for where.
                        Rectangle {
                            id: usageBadge
                            readonly property var counts: bin.usage[cell.item.path] || null
                            readonly property int total: counts ? counts.video + counts.audio : 0
                            visible: total > 0 && !cell.item.isBin
                            anchors { left: parent.left; top: parent.top; margins: 4 }
                            width: usageRow.implicitWidth + 8
                            height: 16
                            radius: 2
                            color: usageMouse.containsMouse ? Style.accent : Style.badgeBack
                            Row {
                                id: usageRow
                                anchors.centerIn: parent
                                spacing: 3
                                Icon { name: "sequence"; size: 10; color: usageMouse.containsMouse ? Style.accentText : "white"; anchors.verticalCenter: parent.verticalCenter }
                                Text { text: Math.max(usageBadge.counts ? usageBadge.counts.video : 0, usageBadge.counts ? usageBadge.counts.audio : 0); color: usageMouse.containsMouse ? Style.accentText : "white"; font.pixelSize: Math.max(8, Math.round((Style.small - 2) * bin.fontScale)) }
                            }
                            MouseArea {
                                id: usageMouse
                                anchors.fill: parent
                                anchors.margins: -2
                                z: 5
                                hoverEnabled: true
                                cursorShape: Qt.PointingHandCursor
                                onClicked: bin.showUses(cell.item, usageBadge)
                            }
                        }
                        Rectangle {
                            visible: cell.item.durationText !== ""
                            anchors { right: parent.right; bottom: parent.bottom; margins: 4 }
                            width: durationLabel.implicitWidth + 8
                            height: durationLabel.implicitHeight + 2
                            radius: 2
                            color: Style.badgeBack
                            Text {
                                id: durationLabel
                                anchors.centerIn: parent
                                text: cell.item.durationText
                                color: "white"
                                font.pixelSize: Math.max(8, Math.round((Style.small - 1) * bin.fontScale))
                                font.features: { "tnum": 1 }
                            }
                        }
                        Rectangle {
                            visible: proxyState !== "none"
                            anchors { left: parent.left; bottom: parent.bottom; margins: 4 }
                            width: proxyLabel.implicitWidth + 8
                            height: proxyLabel.implicitHeight + 2
                            radius: 2
                            color: proxyState === "ready" ? Style.proxyReady : Style.proxyPending
                            Text { id: proxyLabel; anchors.centerIn: parent; text: proxyState === "ready" ? qsTr("PROXY") : qsTr("…"); color: "white"; font.pixelSize: Math.max(8, Math.round((Style.small - 2) * bin.fontScale)) }
                        }
                    }
                    Rectangle {
                        id: tileLabel
                        anchors { top: thumb.bottom; topMargin: 6; left: parent.left }
                        width: 9
                        height: 9
                        radius: 1
                        color: Style.itemColor(cell.item.label, bin.labelKind(cell.item), cell.item.isBin ? Style.binColor : cell.item.isSequence ? Style.sequenceClip : cell.item.hasVideo ? Style.videoClip : Style.audioClip)
                    }
                    Text {
                        visible: bin.renamingKey !== cell.item.path
                        anchors { top: thumb.bottom; topMargin: 4; left: tileLabel.right; leftMargin: 5; right: parent.right }
                        text: cell.item.name
                        color: cell.item.offline ? Style.danger : Style.text
                        font.pixelSize: Math.round(Style.small * bin.fontScale)
                        elide: Text.ElideMiddle
                    }
                    Text {
                        visible: cell.freeform && bin.freeformInfo !== ""
                        objectName: "freeformInfo"
                        anchors { top: thumb.bottom; topMargin: 20; left: parent.left; leftMargin: 14; right: parent.right }
                        text: visible ? bin.cellValue(cell.item, bin.freeformInfo) : ""
                        color: Style.textDim
                        font.pixelSize: Math.round((Style.small - 1) * bin.fontScale)
                        elide: Text.ElideRight
                    }
                    ItemMouse { anchors.fill: parent; item: cell.item; freeform: cell.freeform; tile: true }
                    // A touch on the tile brings up its thumbnail controls (passive:
                    // the tap still selects and drags as a click does).
                    TapHandler {
                        acceptedDevices: PointerDevice.TouchScreen
                        gesturePolicy: TapHandler.DragThreshold
                        onTapped: bin.touchTile(cell.item)
                    }
                    // Made only on the tile showing them.
                    Loader {
                        objectName: "thumbControls"
                        active: bin.controlsOn(cell.item)
                        anchors { left: thumb.left; right: thumb.right; bottom: thumb.bottom; margins: 6; bottomMargin: 8 }
                        height: 22
                        sourceComponent: ThumbControls { item: cell.item }
                    }
                    DropArea {
                        id: tileDrop
                        enabled: cell.item.isBin
                        anchors.fill: parent
                        keys: ["a1edit/media", "a1edit/bin"]
                        onEntered: (drag) => { if (Ui.dragMedia && Ui.dragMedia.path === cell.item.path) drag.accepted = false }
                        onDropped: bin.dropInto(cell.item.binId)
                    }
                    // Icon view: dropping a clip from this bin on another puts it
                    // before that one, in User Order.
                    DropArea {
                        id: orderDrop
                        enabled: !cell.freeform && !cell.item.isBin && !cell.item.isSearchBin && bin.filter === "" && bin.searchBin === 0
                        anchors.fill: parent
                        keys: ["a1edit/media"]
                        onEntered: (drag) => {
                            const dragged = Ui.dragMedia ? Ui.dragMedia.path : ""
                            if (dragged === "" || dragged === cell.item.path || !bin.rows.some(r => r.item.path === dragged))
                                drag.accepted = false
                        }
                        onDropped: {
                            const dragged = Ui.dragMedia ? Ui.dragMedia.path : ""
                            if (bin.editable())
                                bin.reorder(bin.selected.includes(dragged) ? bin.selected : [dragged], cell.item.path)
                        }
                    }
                    Rectangle {
                        visible: orderDrop.containsDrag
                        x: -6
                        width: 2
                        height: thumb.height
                        color: Style.accent
                    }
                    Loader {
                        active: bin.renamingKey === cell.item.path
                        anchors { top: thumb.bottom; topMargin: 1; left: parent.left; right: parent.right }
                        sourceComponent: RenameField { item: cell.item }
                    }
                }
            }
    }

    Component {
        id: rowDelegate
        Item {
            id: line
            required property int index
            readonly property int position: {
                const n = Math.max(1, bin.slotCount)
                const first = bin.firstRow
                return first + (index - first % n + n) % n
            }
            y: position * bin.rowHeight
            readonly property var modelData: bin.rows[position] || ({ item: {}, depth: 0 })
            readonly property var item: modelData.item
            opacity: item.hidden ? 0.45 : 1
            readonly property bool chosen: bin.selectedSet[item.path] === true
            width: content.width
            height: bin.rowHeight
            Rectangle {
                anchors.fill: parent
                color: rowDrop.containsDrag ? Style.wash(0.3) : line.chosen ? Style.selection : rowHover.hovered ? Style.hover : "transparent"
                HoverHandler { id: rowHover }
                Row {
                    anchors.fill: parent
                    anchors.leftMargin: 6
                    Item {
                        width: list.nameWidth
                        height: parent.height
                        Row {
                            x: line.modelData.depth * 16
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: 6
                            Item {
                                width: 12
                                height: 12
                                Icon {
                                    visible: line.item.isBin
                                    anchors.centerIn: parent
                                    name: bin.expanded[line.item.binId] ? "chevronDown" : "chevronRight"
                                    size: 9
                                    color: Style.textDim
                                }
                            }
                            Rectangle {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 10
                                height: 10
                                radius: 1
                                color: Style.itemColor(line.item.label, bin.labelKind(line.item), line.item.isBin ? Style.binColor : line.item.isSequence ? Style.sequenceClip : line.item.hasVideo ? Style.videoClip : Style.audioClip)
                            }
                            Icon {
                                anchors.verticalCenter: parent.verticalCenter
                                name: line.item.isBin ? "folder" : line.item.isSearchBin ? "search" : line.item.isTextStyle ? "type" : line.item.isShortcut ? "exportArrow" : line.item.offline ? "close" : line.item.isSequence ? "sequence" : line.item.hasVideo ? "film" : "wave"
                                size: 12
                                color: line.item.isBin || line.item.isSearchBin ? Style.binColor : line.item.offline ? Style.danger : line.item.isSequence ? Style.sequenceClip : line.item.hasVideo ? Style.videoClip : Style.audioClip
                            }
                            Text {
                                visible: bin.renamingKey !== line.item.path
                                width: list.nameWidth - line.modelData.depth * 16 - 60
                                text: line.item.name
                                color: line.item.offline ? Style.danger : Style.text
                                font.pixelSize: Math.round(Style.body * bin.fontScale)
                                elide: Text.ElideMiddle
                            }
                        }
                    }
                    Repeater {
                        model: bin.shownColumns
                        Cell {
                            required property var modelData
                            width: modelData.width
                            height: line.height
                            mono: modelData.mono === true
                            text: modelData.check ? "" : bin.cellValue(line.item, modelData.id)
                        }
                    }
                }
                ItemMouse { anchors.fill: parent; item: line.item }
                // Fields I can type in or tick, above the row's mouse area: a
                // click on a picked row's field edits it.
                Item {
                    x: 6 + list.nameWidth
                    width: bin.columnsWidth
                    height: parent.height
                    Repeater {
                        model: bin.fieldColumns
                        Item {
                            id: field
                            x: modelData.left
                            required property var modelData
                            readonly property bool editing: bin.editCell !== null && bin.editCell.key === line.item.path && bin.editCell.column === modelData.id
                            readonly property bool usable: (modelData.edit === true || modelData.check === true) && !line.item.isBin && !line.item.isSearchBin
                            width: modelData.width
                            height: parent.height
                            // Made only in a check column: a CheckBox in every cell of
                            // every row was most of making the rows a search brings in.
                            Loader {
                                active: field.modelData.check === true && field.usable
                                anchors.verticalCenter: parent.verticalCenter
                                x: 4
                                sourceComponent: PCheckBox {
                                    checked: bin.cellValue(line.item, field.modelData.id) === true
                                    onToggled: bin.setMetadata(line.item.path, field.modelData.id, checked)
                                }
                            }
                            MouseArea {
                                enabled: field.usable && field.modelData.edit === true && !field.editing
                                anchors.fill: parent
                                property bool wasPicked: false
                                onPressed: (event) => {
                                    bin.activate()
                                    wasPicked = line.chosen && bin.selected.length === 1
                                    if (!wasPicked)
                                        bin.select(line.item, (event.modifiers & Qt.ControlModifier) ? 1 : (event.modifiers & Qt.ShiftModifier) ? 2 : 0)
                                }
                                onClicked: if (wasPicked) bin.startEdit(line.item.path, field.modelData.id)
                                onDoubleClicked: bin.startEdit(line.item.path, field.modelData.id)
                            }
                            Loader {
                                active: field.editing
                                anchors.fill: parent
                                anchors.margins: 1
                                sourceComponent: MetaField { item: line.item; column: field.modelData.id }
                            }
                        }
                    }
                }
                // The disclosure triangle sits above the row's mouse area.
                MouseArea {
                    visible: line.item.isBin
                    x: 6 + line.modelData.depth * 16 - 4
                    width: 20
                    height: parent.height
                    onClicked: {
                        const next = Object.assign({}, bin.expanded)
                        next[line.item.binId] = !next[line.item.binId]
                        bin.expanded = next
                    }
                }
                DropArea {
                    id: rowDrop
                    enabled: line.item.isBin
                    anchors.fill: parent
                    keys: ["a1edit/media", "a1edit/bin"]
                    onEntered: (drag) => { if (Ui.dragMedia && Ui.dragMedia.path === line.item.path) drag.accepted = false }
                    onDropped: bin.dropInto(line.item.binId)
                }
                Loader {
                    active: bin.renamingKey === line.item.path
                    x: 6 + line.modelData.depth * 16 + 46
                    width: list.nameWidth - x
                    height: parent.height
                    sourceComponent: RenameField { item: line.item }
                }
            }
        }
    }

    component Cell: Text {
        property bool mono: false
        height: bin.rowHeight
        leftPadding: 4
        rightPadding: 6
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        color: Style.textDim
        font.pixelSize: Math.round(Style.small * bin.fontScale)
        font.features: mono ? { "tnum": 1 } : {}
    }

    component FreeformCanvas: Flickable {
        WheelScroller {}
        id: area
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: PScrollBar {}
        ScrollBar.horizontal: PScrollBar {}
        // Positions are kept in tile widths; a cell is one tile plus its gap.
        readonly property real tile: mediaPool.freeformTileSize
        readonly property real cellW: 1 + 12 / tile
        readonly property real cellH: (tile * 9 / 16 + 28 + (bin.freeformInfo !== "" ? 14 : 0) + 12) / tile
        readonly property int columns: Math.max(1, Math.floor((width + 12) / (cellW * tile)))
        // The scroll position in 200 px steps, for the tiles' near test.
        readonly property real viewLeft: Math.floor(contentX / 200) * 200
        readonly property real viewTop: Math.floor(contentY / 200) * 200
        property point dragOffset: Qt.point(0, 0)
        property bool moving: false
        // Where every tile on screen sits: its saved spot, or, for one I
        // haven't placed yet, the first grid cell no placed tile covers.
        // Kept only in the Freeform View: every edit that changed a
        // sequence's length laid out all 1,000 tiles of the hidden canvas.
        readonly property var placed: { bin.poolRevision; return bin.freeformMode ? layout() : ({}) }
        function layout() {
            const saved = mediaPool.freeformPositions()
            const out = {}
            // The grid cells covered by placed tiles, as a set: each new tile
            // checked every placed one before (quadratic on a big bin).
            const taken = new Set()
            const cellKey = (x, y) => Math.round(x / cellW) + ":" + Math.round(y / cellH)
            for (const r of bin.rows)
                if (saved[r.item.path]) {
                    out[r.item.path] = saved[r.item.path]
                    taken.add(cellKey(saved[r.item.path].x, saved[r.item.path].y))
                }
            let slot = 0
            for (const r of bin.rows) {
                if (out[r.item.path])
                    continue
                for (;; ++slot) {
                    const p = { x: (slot % columns) * cellW, y: Math.floor(slot / columns) * cellH }
                    if (!taken.has(cellKey(p.x, p.y))) {
                        out[r.item.path] = p
                        taken.add(cellKey(p.x, p.y))
                        ++slot
                        break
                    }
                }
            }
            return out
        }
        readonly property point extent: {
            let w = 0, h = 0
            for (const key in placed) {
                w = Math.max(w, placed[key].x + 1)
                h = Math.max(h, placed[key].y + cellH)
            }
            return Qt.point(w * tile, h * tile)
        }
        contentWidth: Math.max(width, extent.x + 40)
        contentHeight: Math.max(height, extent.y + 40)

        function moveBy(dx, dy) {
            moving = true
            dragOffset = Qt.point(dx, dy)
        }
        function cancelMove() {
            moving = false
            dragOffset = Qt.point(0, 0)
        }
        // Drops the dragged tiles where they are; with Alt each one snaps to
        // the grid, as Premiere's Alt-drag does.
        function commitMove(snap) {
            const next = {}
            for (const key of bin.selected) {
                const p = placed[key]
                if (!p)
                    continue
                let x = Math.max(0, p.x + dragOffset.x / tile), y = Math.max(0, p.y + dragOffset.y / tile)
                if (snap) {
                    x = Math.round(x / cellW) * cellW
                    y = Math.round(y / cellH) * cellH
                }
                next[key] = { x: x, y: y }
            }
            cancelMove()
            pinAll()
            mediaPool.setFreeformPositions(next)
        }
        // Saves where the auto-placed tiles are, so moving one tile doesn't
        // reshuffle the ones that were only filling the grid.
        function pinAll() {
            const saved = mediaPool.freeformPositions()
            const all = bin.freeformMode ? placed : layout()
            const pins = {}
            for (const key in all)
                if (!saved[key])
                    pins[key] = all[key]
            if (Object.keys(pins).length > 0)
                mediaPool.setFreeformPositions(pins)
        }

        WheelHandler {
            // Ctrl+wheel changes the clip size, as the zoom slider does.
            acceptedModifiers: Qt.ControlModifier
            onWheel: (event) => mediaPool.freeformTileSize = mediaPool.freeformTileSize * (event.angleDelta.y > 0 ? 1.1 : 1 / 1.1)
        }

        // Empty canvas: click clears the selection, drag draws a marquee.
        MouseArea {
            width: area.contentWidth
            height: area.contentHeight
            preventStealing: true
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            property point from
            property var base: []
            property var baseSet: ({})
            onPressed: (event) => {
                bin.activate()
                bin.renamingKey = ""
                from = Qt.point(event.x, event.y)
                base = (event.modifiers & (Qt.ControlModifier | Qt.ShiftModifier)) ? bin.selected : []
                baseSet = {}
                for (const k of base)
                    baseSet[k] = true
                bin.setSelection(base)
                if (event.button === Qt.RightButton)
                    bin.showMenu(null)
            }
            onPositionChanged: (event) => {
                if (!(pressedButtons & Qt.LeftButton))
                    return
                const x0 = Math.min(from.x, event.x), x1 = Math.max(from.x, event.x)
                const y0 = Math.min(from.y, event.y), y1 = Math.max(from.y, event.y)
                marquee.x = x0; marquee.y = y0; marquee.width = x1 - x0; marquee.height = y1 - y0
                marquee.visible = true
                const hits = []
                for (const r of bin.rows) {
                    const p = area.placed[r.item.path]
                    if (!p)
                        continue
                    const tx = p.x * area.tile, ty = p.y * area.tile
                    if (tx < x1 && tx + area.tile > x0 && ty < y1 && ty + area.tile * 9 / 16 + 28 > y0 && !baseSet[r.item.path])
                        hits.push(r.item.path)
                }
                const next = base.concat(hits)
                if (next.length !== bin.selected.length || next.some((k, i) => k !== bin.selected[i]))
                    bin.setSelection(next)
            }
            onReleased: marquee.visible = false
            onDoubleClicked: Ui.run("file.import")
        }
        Repeater {
            model: freeformModel
            delegate: freeformDelegate
        }
        Rectangle {
            id: marquee
            visible: false
            z: 10
            color: Qt.alpha(Style.accent, 0.15)
            border.color: Style.accent
        }
    }

    PMenu {
        id: freeformMenu
        PMenuItem { command: "project.alignToGrid" }
        PMenuItem { command: "project.resetToGrid" }
        PMenuSeparator {}
        PMenu {
            title: qsTr("Clip Size")
            Repeater {
                model: [[qsTr("Small"), 100], [qsTr("Medium"), 150], [qsTr("Large"), 220], [qsTr("Extra Large"), 320]]
                PMenuItem {
                    required property var modelData
                    text: modelData[0]
                    checkable: true
                    checked: Math.abs(mediaPool.freeformTileSize - modelData[1]) < 1
                    onTriggered: mediaPool.freeformTileSize = modelData[1]
                }
            }
        }
    }

    component LabelMenu: PMenu {
        title: qsTr("Label")
        Repeater {
            model: Style.labels
            PMenuItem {
                required property var modelData
                required property int index
                text: modelData.name
                onTriggered: if (bin.editable()) mediaPool.setLabel(bin.selected, index)
            }
        }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Default"); onTriggered: if (bin.editable()) mediaPool.setLabel(bin.selected, -1) }
    }

    PMenu {
        id: binMenu
        PMenuItem { text: qsTr("Open Bin"); onTriggered: bin.openItem(bin.menuItem) }
        PMenuItem { text: qsTr("New Bin"); onTriggered: { if (!bin.editable()) return; const id = mediaPool.newBin("", bin.menuItem.binId); bin.expanded = Object.assign({}, bin.expanded, { [bin.menuItem.binId]: true }); bin.setSelection(["bin:" + id]); bin.renamingKey = "bin:" + id } }
        PMenuItem { text: qsTr("Rename"); onTriggered: bin.startEdit(bin.menuItem.path, "name") }
        LabelMenu {}
        PMenuSeparator {}
        PMenuItem { text: bin.menuItem && bin.menuItem.hidden ? qsTr("Unhide") : qsTr("Hide"); onTriggered: bin.hideSelected(!(bin.menuItem && bin.menuItem.hidden)) }
        PMenuItem { text: qsTr("View Hidden"); checkable: true; checked: bin.viewHidden; onTriggered: bin.viewHidden = !bin.viewHidden }
        PMenuItem { text: qsTr("Clear"); onTriggered: Ui.run("project.removeItem") }
    }
    PMenu {
        id: mediaMenu
        // Grouped as Premiere's: open and place, make new items from it,
        // timing and settings, the file behind it, organising, then removal.
        PMenuItem { text: qsTr("Open in Source Monitor"); onTriggered: bin.openItem(Object.assign({}, bin.menuItem, { isSequence: false })) }
        PMenuItem { text: qsTr("Insert at Playhead"); onTriggered: timeline.placeMedia(bin.menuItem.path, program.position, -1, true, bin.menuItem.inUs, bin.menuItem.outUs) }
        PMenuItem { text: qsTr("Overwrite at Playhead"); onTriggered: timeline.placeMedia(bin.menuItem.path, program.position, -1, false, bin.menuItem.inUs, bin.menuItem.outUs) }
        // Source transcripts: transcribe the clip, or read it in the Text
        // panel with the clip in the Source monitor.
        PMenuItem {
            objectName: "projectTranscribe"
            text: qsTr("Transcribe")
            enabled: bin.menuItem && bin.menuItem.hasAudio === true && !transcriber.busy
            onTriggered: {
                const paths = bin.selected.filter(p => typeof p === "string" && p.indexOf("/") >= 0 && !transcriber.hasTranscript(p))
                if (paths.length === 0 && bin.menuItem && !transcriber.hasTranscript(bin.menuItem.path))
                    paths.push(bin.menuItem.path)
                if (paths.length > 0)
                    transcriber.transcribe(paths)
                else
                    Ui.toast(qsTr("Already transcribed"))
            }
        }
        PMenuItem {
            objectName: "projectOpenTranscript"
            text: qsTr("Open Transcript")
            enabled: { transcriber.revision; return bin.menuItem && transcriber.hasTranscript(bin.menuItem.path) }
            onTriggered: {
                bin.openItem(Object.assign({}, bin.menuItem, { isSequence: false }))
                Ui.showPanel("text")
                textPanel.tab = 0
                textPanel.sourceMode = true
            }
        }
        PMenuSeparator {}
        PMenuItem { enabled: bin.menuItem && !bin.menuItem.isSubclip; text: qsTr("New Sequence From Clip"); onTriggered: Ui.run("internal.sequenceFromClip") }
        PMenuItem { text: qsTr("New Bin from Selection"); onTriggered: { if (!bin.editable()) return; const keys = bin.selected; const id = mediaPool.newBin("", bin.currentBin); mediaPool.moveToBin(keys, id); bin.setSelection(["bin:" + id]); bin.renamingKey = "bin:" + id } }
        PMenuItem {
            enabled: bin.menuItem && !bin.menuItem.isSubclip
            text: qsTr("Make Subclip…")
            onTriggered: {
                const item = bin.menuItem
                Ui.run("internal.makeSubclip:" + item.path)
            }
        }
        PMenuItem { visible: bin.menuItem && bin.menuItem.isSubclip === true; height: visible ? implicitHeight : 0; command: "clip.editSubclip" }
        PMenuItem { visible: bin.menuItem && bin.menuItem.isSubclip === true; height: visible ? implicitHeight : 0; text: qsTr("Rename"); onTriggered: bin.startEdit(bin.menuItem.path, "name") }
        PMenuItem { command: "clip.createMulticam" }
        PMenuSeparator {}
        // On master clips: the speed new instances get, and a gain every
        // instance plays at.
        PMenuItem {
            objectName: "masterSpeedItem"
            enabled: bin.menuItem && !bin.menuItem.isSubclip && !bin.menuItem.isStill
            text: qsTr("Speed/Duration…")
            onTriggered: speedDialog.openForMedia(bin.selected.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://")))
        }
        PMenuItem {
            objectName: "masterGainItem"
            enabled: bin.menuItem && !bin.menuItem.isSubclip && bin.menuItem.hasAudio === true
            text: qsTr("Audio Gain…")
            onTriggered: audioGainDialog.openForMedia(bin.selected.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://")))
        }
        // Audacity's Macros on files: the chosen media through a Process
        // Audio step or a saved macro, each written as a new file beside it.
        PMenuItem {
            objectName: "batchProcessAudioItem"
            enabled: bin.menuItem && !bin.menuItem.isSubclip && bin.menuItem.hasAudio === true
            text: qsTr("Batch Process Audio…")
            onTriggered: audioProcessDialog.openForFiles(bin.selected.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://")))
        }
        // Master clip effects off for these media, or on again.
        PMenuItem {
            objectName: "toggleMasterEffects"
            readonly property var paths: bin.selected.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://"))
            readonly property bool anyOn: paths.some(p => timeline.masterEffectsEnabled(p))
            enabled: paths.some(p => timeline.masterEffects(p).length > 0)
            text: anyOn || !enabled ? qsTr("Disable Masterclip Effects") : qsTr("Enable Masterclip Effects")
            onTriggered: timeline.setMasterEffectsEnabled(paths, !anyOn)
        }
        PMenu {
            title: qsTr("Modify")
            PMenuItem { enabled: bin.menuItem && !bin.menuItem.isSubclip; text: qsTr("Interpret Footage…"); onTriggered: Ui.run("clip.interpret") }
            PMenuItem { command: "clip.audioChannels" }
            PMenuItem { command: "clip.modifyTimecode" }
        }
        PMenuItem { enabled: bin.menuItem && !bin.menuItem.isSubclip && bin.menuItem.hasVideo; text: qsTr("Source Settings…"); onTriggered: sourceSettingsDialog.openFor(bin.selected) }
        PMenuItem { command: "file.propertiesSelection" }
        PMenuSeparator {}
        PMenuItem { command: "file.linkMedia" }
        PMenuItem { command: "clip.replaceFootage" }
        PMenuItem {
            enabled: bin.menuItem && !bin.menuItem.isSubclip && !bin.menuItem.offline
            text: qsTr("Make Offline")
            onTriggered: if (bin.editable()) mediaPool.makeOffline(bin.selected.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://")))
        }
        PMenuItem { visible: bin.menuItem && bin.menuItem.offline === true; height: visible ? implicitHeight : 0; command: "file.editOffline" }
        PMenuItem { command: "clip.mergeClips" }
        PMenu {
            title: qsTr("Proxy")
            PMenuItem { text: qsTr("Create Proxies"); onTriggered: proxies.create([bin.menuItem.path]) }
            PMenuItem { text: qsTr("Attach Proxy…"); onTriggered: Ui.run("internal.attachProxy:" + bin.menuItem.path) }
            PMenuItem { text: qsTr("Delete Proxy"); onTriggered: proxies.remove(bin.menuItem.path) }
        }
        PMenuSeparator {}
        LabelMenu {}
        PMenuItem { text: bin.menuItem && bin.menuItem.hidden ? qsTr("Unhide") : qsTr("Hide"); onTriggered: bin.hideSelected(!(bin.menuItem && bin.menuItem.hidden)) }
        PMenuItem { text: qsTr("View Hidden"); checkable: true; checked: bin.viewHidden; onTriggered: bin.viewHidden = !bin.viewHidden }
        PMenuItem { visible: bin.freeformMode; height: visible ? implicitHeight : 0; enabled: bin.selected.length > 1; text: qsTr("Stack"); onTriggered: bin.stackSelected() }
        PMenuItem { visible: bin.freeformMode; height: visible ? implicitHeight : 0; text: qsTr("Unstack"); onTriggered: bin.unstackSelected() }
        PMenuItem { command: "project.automate" }
        PMenuSeparator {}
        PMenuItem { command: "project.setPosterFrame" }
        PMenuItem { command: "project.clearPosterFrame" }
        PMenuSeparator {}
        PMenuItem { command: "edit.editOriginal" }
        PMenuItem {
            enabled: bin.menuItem && !bin.menuItem.offline
            text: Qt.platform.os === "osx" ? qsTr("Reveal in Finder") : Qt.platform.os === "windows" ? qsTr("Reveal in Explorer") : qsTr("Reveal in File Manager")
            onTriggered: {
                theme.revealInFileManager(bin.menuItem.mediaPath || bin.menuItem.path)
            }
        }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Clear"); onTriggered: Ui.run("project.removeItem") }
        PMenuItem { command: "panel.project.deleteOptions" }
    }
    // A search bin: open, rename or remove it; what it finds stays put.
    PMenu {
        id: searchMenu
        PMenuItem { text: qsTr("Open Search Bin"); onTriggered: bin.openItem(bin.menuItem) }
        PMenuItem { text: qsTr("Rename"); onTriggered: bin.startEdit(bin.menuItem.path, "name") }
        LabelMenu {}
        PMenuSeparator {}
        PMenuItem { text: qsTr("Clear"); onTriggered: Ui.run("project.removeItem") }
    }
    // Icon view > Sort Icons.
    PMenu {
        id: sortIconsMenu
        PMenuItem { text: qsTr("User Order"); checkable: true; checked: bin.iconSort === "user"; onTriggered: bin.setView("iconSort", "user") }
        PMenuItem { text: qsTr("List View Sort"); checkable: true; checked: bin.iconSort === "list"; onTriggered: bin.setView("iconSort", "list") }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Ascending"); checkable: true; checked: bin.sortAscending; onTriggered: { bin.sortAscending = true; bin.setView("iconSort", "list") } }
        PMenuItem { text: qsTr("Descending"); checkable: true; checked: !bin.sortAscending; onTriggered: { bin.sortAscending = false; bin.setView("iconSort", "list") } }
        PMenuSeparator {}
        // Quick sort fields including Date Imported / Date Modified / Type (#84).
        PMenuItem { objectName: "sortDateImported"; text: qsTr("Date Imported"); checkable: true; checked: bin.sortKey === "dateImported"; onTriggered: { bin.sortKey = "dateImported"; bin.sortAscending = false; bin.setView("iconSort", "list") } }
        PMenuItem { objectName: "sortDateModified"; text: qsTr("Date Modified"); checkable: true; checked: bin.sortKey === "dateModified"; onTriggered: { bin.sortKey = "dateModified"; bin.sortAscending = false; bin.setView("iconSort", "list") } }
        PMenuItem { objectName: "sortType"; text: qsTr("Type"); checkable: true; checked: bin.sortKey === "type"; onTriggered: { bin.sortKey = "type"; bin.setView("iconSort", "list") } }
        PMenuSeparator {}
        // Metadata Sort: any column, the same the List view sorts by.
        Repeater {
            model: bin.columnDefs
            PMenuItem {
                required property var modelData
                text: modelData.title
                checkable: true
                checked: bin.iconSort === "list" && bin.sortKey === modelData.id
                onTriggered: { bin.sortKey = modelData.id; bin.setView("iconSort", "list") }
            }
        }
    }
    // The usage badge: every place the clip is used, to jump there.
    property var usesList: []
    function showUses(item, anchor) {
        // A linked clip's sound is the same use as its picture.
        const all = clipOps.usesOf(item.path)
        usesList = all.filter(u => u.video || !all.some(v => v.video && v.sequenceId === u.sequenceId && v.frame === u.frame))
        usesMenu.popup(anchor, 0, anchor.height)
    }
    function jumpTo(use) {
        timeline.openSequence(use.sequenceId)
        Ui.activePanel = "timeline"
        Ui.activeMonitor = "program"
        program.seek(use.frame)
        timeline.selectIds([use.clipId])
    }
    PMenu {
        id: usesMenu
        Repeater {
            model: bin.usesList
            PMenuItem {
                required property var modelData
                text: qsTr("%1: %2 (%3)").arg(modelData.sequence).arg(timeline.timecode(modelData.frame))
                          .arg(modelData.video ? qsTr("Video") : qsTr("Audio"))
                onTriggered: bin.jumpTo(modelData)
            }
        }
    }
    PMenu {
        id: sequenceMenu
        PMenuItem { text: qsTr("Open in Timeline"); onTriggered: bin.openItem(bin.menuItem) }
        PMenuItem { text: qsTr("Sequence Settings…"); onTriggered: { timeline.openSequence(bin.menuItem.sequenceId); Ui.run("sequence.settings") } }
        PMenuItem { text: qsTr("Rename"); onTriggered: bin.startEdit(bin.menuItem.path, "name") }
        PMenuItem { text: qsTr("Duplicate"); onTriggered: if (bin.editable()) timeline.duplicateSequence(bin.menuItem.sequenceId) }
        PMenuSeparator {}
        LabelMenu {}
        PMenuItem { text: qsTr("New Bin from Selection"); onTriggered: { if (!bin.editable()) return; const keys = bin.selected; const id = mediaPool.newBin("", bin.currentBin); mediaPool.moveToBin(keys, id); bin.setSelection(["bin:" + id]); bin.renamingKey = "bin:" + id } }
        PMenuSeparator {}
        PMenuItem { text: bin.menuItem && bin.menuItem.hidden ? qsTr("Unhide") : qsTr("Hide"); onTriggered: bin.hideSelected(!(bin.menuItem && bin.menuItem.hidden)) }
        PMenuItem { text: qsTr("View Hidden"); checkable: true; checked: bin.viewHidden; onTriggered: bin.viewHidden = !bin.viewHidden }
        PMenuItem { text: qsTr("Delete"); enabled: timeline.sequences.length > 1; onTriggered: if (bin.editable()) timeline.deleteSequence(bin.menuItem.sequenceId) }
    }
    PMenu {
        id: emptyMenu
        PMenuItem { command: "file.import" }
        PMenuItem { command: "project.newBin" }
        PMenuItem { command: "project.newSearchBin" }
        PMenuItem { command: "file.newSequence" }
        PMenuItem { command: "graphics.newTitle" }
        PMenu {
            title: qsTr("New Item")
            PMenuItem { command: "new.adjustment" }
            PMenuItem { command: "new.bars" }
            PMenuItem { command: "new.generateAudio" }
            PMenuItem { command: "new.hdBars" }
            PMenuItem { command: "new.offlineFile" }
            PMenuItem { command: "new.leader" }
            PMenuItem { command: "new.blackVideo" }
            PMenuItem { command: "new.colorMatte" }
            PMenuItem { command: "new.transparent" }
        }
        PMenuSeparator {}
        PMenuItem { text: qsTr("Create Proxies for All Media"); onTriggered: proxies.create(mediaPool.paths()) }
        PMenuItem { text: qsTr("View Hidden"); checkable: true; checked: bin.viewHidden; onTriggered: bin.viewHidden = !bin.viewHidden }
        PMenuSeparator { visible: bin.freeformMode; height: visible ? implicitHeight : 0 }
        PMenuItem { visible: bin.freeformMode; height: visible ? implicitHeight : 0; command: "project.alignToGrid" }
        PMenuItem { visible: bin.freeformMode; height: visible ? implicitHeight : 0; command: "project.resetToGrid" }
        PMenuItem { visible: bin.freeformMode; height: visible ? implicitHeight : 0; text: qsTr("Save as New Layout…")
                    onTriggered: prompt.ask(qsTr("Save as New Layout"), qsTr("Layout %1").arg(bin.freeformLayoutNames.length + 1), (name) => bin.saveFreeformLayout(name)) }
        PMenu {
            title: qsTr("Restore Layout")
            enabled: bin.freeformMode && bin.freeformLayoutNames.length > 0
            Repeater { model: bin.freeformLayoutNames; PMenuItem { required property string modelData; text: modelData; onTriggered: bin.restoreFreeformLayout(modelData) } }
        }
        PMenu {
            title: qsTr("Delete Layout")
            enabled: bin.freeformMode && bin.freeformLayoutNames.length > 0
            Repeater { model: bin.freeformLayoutNames; PMenuItem { required property string modelData; text: modelData; onTriggered: bin.deleteFreeformLayout(modelData) } }
        }
        PMenu {
            title: qsTr("Clip Metadata Display")
            enabled: bin.freeformMode
            Repeater {
                model: [["", qsTr("Name Only")], ["duration", qsTr("Media Duration")], ["fps", qsTr("Frame Rate")], ["mediaStart", qsTr("Media Start")],
                        ["video", qsTr("Video Info")], ["audio", qsTr("Audio Info")], ["label", qsTr("Label")], ["videoUsage", qsTr("Video Usage")]]
                PMenuItem { required property var modelData; text: modelData[1]; checkable: true; checked: bin.freeformInfo === modelData[0]; onTriggered: bin.setFreeformInfo(modelData[0]) }
            }
        }
    }
    PMenu {
        id: newItemMenu
        PMenuItem { command: "project.newBin" }
        PMenuItem { command: "file.newSequence" }
        PMenuItem { command: "graphics.newTitle" }
        PMenuSeparator {}
        PMenuItem { command: "new.adjustment" }
        PMenuItem { command: "new.bars" }
        PMenuItem { command: "new.hdBars" }
        PMenuItem { command: "new.offlineFile" }
        PMenuItem { command: "new.leader" }
        PMenuItem { command: "new.blackVideo" }
        PMenuItem { command: "new.colorMatte" }
        PMenuItem { command: "new.transparent" }
    }
}
