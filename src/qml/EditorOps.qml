import QtQuick
import A1Edit
QtObject {
    id: ops
    property var confirm: null
    property var prompt: null
    function monitor() { return Ui.panelItems[Ui.activeMonitor === "source" ? "source" : "program"] }
    function programDisplay(mode) {
        Ui.showPanel("program")
        Ui.activeMonitor = "program"
        Ui.panelItems.program.displayMode = mode
    }
    function projectPanel() { return Ui.panelItems.project }
    function projectView() { mediaPool.viewStateRevision; return mediaPool.viewState("projectPanel") || ({}) }
    function projectCommand(name, label, keys, checked) {
        const c = { id: "panel.project." + name, label: label, category: qsTr("Project Panel"), keys: keys,
                    run: () => projectPanel().command(name) }
        if (checked) c.checked = checked
        return c
    }
    function panelCommand(panel, category, name, label, keys) {
        return { id: "panel." + panel + "." + name, label: label, category: category, keys: keys,
                 run: () => Ui.ensurePanel(panel).command(name) }
    }
    function splitMarks() { mediaPool.viewStateRevision; return mediaPool.viewState("splitMarks") || ({}) }
    function markSplit(which) {
        const path = session.sourcePath
        if (path === "") {
            Ui.toast(qsTr("Open a clip in the Source monitor to mark a split edit."))
            return
        }
        const media = mediaPool.get(path)
        const fps = media.fps > 0 ? media.fps : 30
        const from = media.inUs >= 0 ? media.inUs : 0, to = media.outUs > 0 ? media.outUs : media.durationUs
        const all = Object.assign({}, splitMarks())
        const s = Object.assign({ videoIn: from, videoOut: to, audioIn: from, audioOut: to }, splitFor(path) || ({}))
        const out = which.endsWith("Out")
        s[which] = Math.ceil((source.position + (out ? 1 : 0)) / fps * 1e6)
        const side = which.startsWith("video") ? "video" : "audio"
        if (s[side + "Out"] <= s[side + "In"]) out ? s[side + "In"] = 0 : s[side + "Out"] = media.durationUs
        all[path] = s
        mediaPool.setViewState("splitMarks", all)
        mediaPool.setMarks(path, Math.min(s.videoIn, s.audioIn), Math.max(s.videoOut, s.audioOut))
        Ui.activeMonitor = "source"
    }
    function splitFor(path) {
        const s = path !== "" ? splitMarks()[path] : undefined
        if (!s) return null
        const media = mediaPool.get(path)
        return media.inUs === Math.min(s.videoIn, s.audioIn) && media.outUs === Math.max(s.videoOut, s.audioOut) ? s : null
    }
    function goToSplit(which) {
        const s = splitFor(session.sourcePath)
        if (!s) {
            Ui.toast(qsTr("The Source clip has no split marks."))
            return
        }
        const fps = mediaPool.get(session.sourcePath).fps || 30
        Ui.activeMonitor = "source"
        source.seek(Math.max(0, Math.round(s[which] / 1e6 * fps) - (which.endsWith("Out") ? 1 : 0)))
    }
    function editSource(overwrite) {
        const s = splitFor(session.sourcePath)
        if (!s) return session.editSource(overwrite)
        const ids = clipOps.splitEdit(session.sourcePath, program.position, !overwrite, s.videoIn, s.videoOut, s.audioIn, s.audioOut)
        if (ids.length === 0) return false
        let end = 0
        for (const id of ids) {
            const c = timeline.clip(id)
            end = Math.max(end, c.start + c.length)
        }
        program.seek(end)
        return true
    }
    function markerOptions() { mediaPool.viewStateRevision; return mediaPool.viewState("markerOptions") || ({}) }
    function setMarkerOption(key, on) {
        const next = Object.assign({}, markerOptions())
        next[key] = on
        mediaPool.setViewState("markerOptions", next)
    }
    property var markerClipboard: []
    function copyMarkers() {
        markerClipboard = []
        if (markerOptions().copyPaste !== true || timeline.selection.length === 0) return
        const clips = timeline.selection.map(id => timeline.clip(id)).filter(c => c && c.start !== undefined)
        if (clips.length === 0) return
        const from = Math.min(...clips.map(c => c.start)), to = Math.max(...clips.map(c => c.start + c.length))
        markerClipboard = timeline.markers.filter(m => m.frame >= from && m.frame < to)
                                          .map(m => Object.assign({}, m, { offset: m.frame - from }))
    }
    function pasteMarkers(at) {
        if (markerOptions().copyPaste === true && markerClipboard.length > 0) clipOps.pasteMarkers(markerClipboard, at)
    }
    function pickedMedia() {
        const keys = Ui.projectSelection.length > 0 ? Ui.projectSelection : (Ui.selectedMedia !== "" ? [Ui.selectedMedia] : [])
        return keys.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://"))
    }
    function pickedSubclip() {
        const keys = Ui.projectSelection.length > 0 ? Ui.projectSelection : [Ui.selectedMedia]
        return keys.find(k => k && k.startsWith("subclip://")) || ""
    }
    function selectedMulticams() { return timeline.selection.filter(id => clipOps.isMulticam(id) && timeline.clipIsVideo(id)) }
    function renderFolder() {
        return project.path !== "" ? project.path.substring(0, project.path.lastIndexOf("/")) + "/Rendered" : prefs.cacheDirectory + "/Rendered"
    }
    function replaceFromSource(match) {
        if (session.sourcePath === "") {
            Ui.toast(qsTr("Open a clip in the Source Monitor to replace with."))
            return
        }
        if (match)
            clipOps.replaceWithClip(timeline.selection, session.sourcePath, Math.round(source.position / source.fps * 1e6), program.position)
        else
            clipOps.replaceWithClip(timeline.selection, session.sourcePath, session.sourceIn >= 0 ? Math.round(session.sourceIn / source.fps * 1e6) : 0, -1)
    }
    function replaceFromBin() {
        const path = pickedMedia()[0]
        if (!path) {
            Ui.toast(qsTr("Select a clip in the Project panel to replace with."))
            return
        }
        const media = mediaPool.get(path)
        clipOps.replaceWithClip(timeline.selection, path, Math.max(0, media.inUs), -1)
    }
    function modifyTimecode() {
        const path = pickedMedia()[0] || (timeline.selection.length > 0 ? timeline.clip(timeline.selection[0]).path : "")
        if (!path || !mediaPool.get(path).path) {
            Ui.toast(qsTr("Select a clip to set its timecode."))
            return
        }
        const stamps = mediaPool.viewState("timecode") || {}
        const fps = mediaPool.get(path).fps || 30
        prompt.ask(qsTr("Timecode for %1").arg(mediaPool.get(path).name), mediaTimecode(stamps[path] || 0, fps), (text) => {
            const raw = text.trim().split(/[:;.]/)
            const parts = raw.map(p => /^\d+$/.test(p) ? parseInt(p, 10) : NaN)
            while (parts.length < 4) parts.unshift(0)
            if (raw.length > 4 || parts.some(p => isNaN(p) || p < 0) || parts[1] > 59 || parts[2] > 59 || parts[3] >= Math.round(fps)) {
                Ui.toast(qsTr("“%1” isn't a timecode (HH:MM:SS:FF, frames under %2).").arg(text.trim()).arg(Math.round(fps)))
                return
            }
            const next = Object.assign({}, mediaPool.viewState("timecode") || {})
            next[path] = parts[0] * 3600 + parts[1] * 60 + parts[2] + parts[3] / Math.round(fps)
            mediaPool.setViewState("timecode", next)
        })
    }
    function mediaTimecode(seconds, fps) {
        const f = Math.round(fps || 30)
        const frames = Math.round(seconds * f)
        const pad = n => String(n).padStart(2, "0")
        return pad(Math.floor(frames / (3600 * f))) + ":" + pad(Math.floor(frames / (60 * f)) % 60) + ":" + pad(Math.floor(frames / f) % 60) + ":" + pad(frames % f)
    }
    function normalizeMaster() {
        prompt.ask(qsTr("Normalize Master Track to (dB)"), "-3", (text) => {
            const db = parseFloat(text)
            if (!isNaN(db)) clipOps.normalizeMaster(Math.max(-60, Math.min(0, db)))
        })
    }
    property string replacePending: ""
    property Connections relinkWatch: Connections {
        target: project
        function onFileRelinked(from, to, ok) {
            if (from !== ops.replacePending) return
            ops.replacePending = ""
            if (ok)
                Ui.toast(qsTr("Replaced %1 with %2").arg(from.split("/").pop()).arg(to.split("/").pop()))
        }
    }
    function picked(purpose, paths) {
        if (purpose.startsWith("ops:replaceFootage:")) {
            const from = purpose.substring("ops:replaceFootage:".length)
            ops.replacePending = from
            project.relinkFileLater(from, paths[0])
        }
    }
}
