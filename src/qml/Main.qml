import QtQml.Models
import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import A1Edit

ApplicationWindow {
    id: win
    // The one Screen attachment the icons read their pixel ratio from.
    Binding { target: Ui; property: "devicePixelRatio"; value: win.Screen.devicePixelRatio }
    width: 1680
    height: 1000
    minimumWidth: 1100
    minimumHeight: 700
    visible: true
    title: project.title + (project.dirty ? " *" : "") + " · A1Edit"
    color: Style.window
    font.family: Style.font
    font.pixelSize: Style.body

    property bool quitting: false
    property bool discardOnClose: false
    readonly property bool modalOpen: (exportDialog && exportDialog.visible) || (preferencesDialog && preferencesDialog.visible) || (projectSettingsDialog && projectSettingsDialog.visible) || (keyboardDialog && keyboardDialog.visible)
                                      || resetDialog.visible || (sequenceDialog && sequenceDialog.visible) || speedDialog.visible || audioGainDialog.visible
                                      || linkDialog.visible
                                      || prompt.visible || confirm.visible || markerDialog.visible || interpretDialog.visible
                                      || buttonEditor.visible || addGuideDialog.visible
    // The header bar's modes: Import shows the import page over the
    // workspace, Export opens Export Settings, Edit is the workspace and
    // Color the Color workspace (Edit goes back to the one I came from).
    property bool importMode: false
    property string editWorkspace: "editing"
    // Each mode comes back to the workspace it last showed.
    property string colorModeWorkspace: "color"
    // Sequence > Format Template and File > New Sequence from Template.
    function applyFormatTemplate(id, asNew) {
        const result = formatTemplates.apply(id, asNew)
        if (!result || result.sequence === undefined) {
            toast.show(qsTr("The template couldn't be applied."))
            return
        }
        const t = formatTemplates.active()
        if (t.safeZone)
            prefs.screenSafeZone = t.safeZone
        toast.show(result.captions > 0 ? qsTr("%1: %2 clips laid out, %3 captions.").arg(t.name).arg(result.clips).arg(result.captions)
                                       : qsTr("%1: %2 clips laid out. Captions made later take its look.").arg(t.name).arg(result.clips))
    }
    // The Audio Effects menu's folders, in Audition's order with the rest
    // after: [{name, items}], each folder's entries by name. From the
    // Effects panel's own list, so the two never disagree.
    // Made in their own idle step after the Effects panel's list (or when
    // the Clip menu opens first): together they held the GUI for 40 ms.
    property bool audioFxWanted: false
    readonly property var audioFxFolders: {
        if (!audioFxWanted)
            return []
        const order = ["Amplitude and Compression", "Delay and Echo", "Diagnostics", "Filter and EQ", "Modulation", "Noise Reduction/Restoration",
                       "Reverb", "Special", "Stereo Imagery", "Time and Pitch", "Generate"]
        const by = {}
        for (const e of effectsPanel.catalog) {
            if (e.video !== false || e.transition || !String(e.category).startsWith("Audio Effects/"))
                continue
            const name = String(e.category).substring(14)
            if (!by[name])
                by[name] = []
            by[name].push(e)
        }
        const names = Object.keys(by).sort((a, b) => {
            const ia = order.indexOf(a), ib = order.indexOf(b)
            return (ia < 0 ? 99 : ia) - (ib < 0 ? 99 : ib) || a.localeCompare(b)
        })
        return names.map(n => ({ name: n, items: by[n].sort((a, b) => a.name.localeCompare(b.name)) }))
    }
    function setMode(mode) {
        if (mode === "color" || mode === "edit") {
            if (mode === "color" && Ui.workspaceMode !== "color") {
                editWorkspace = Ui.workspace
                switchWorkspace(Ui.modeOf(colorModeWorkspace) === "color" ? colorModeWorkspace : "color")
            } else if (mode === "edit" && Ui.workspaceMode === "color") {
                colorModeWorkspace = Ui.workspace
                switchWorkspace(Ui.modeOf(editWorkspace) === "edit" ? editWorkspace : "editing")
            }
        }
        if (mode === "import") {
            if (exportDialog && exportDialog.opened)
                exportDialog.close()
            win.showHome = false
            importMode = true
        } else if (mode === "export") {
            importMode = false
            win.exportDlg().open()
        } else {
            importMode = false
            if (exportDialog && exportDialog.opened && !exporter.running)
                exportDialog.close()
        }
    }
    property bool showHome: prefs.generalStartup === "home" && !startedWithFile
    property bool startedWithFile: false

    // ---- File dialogs: the desktop portal on Linux, Qt's native dialogs elsewhere ----

    property string pendingPurpose
    property string pendingProxyFor
    property string pendingLocate
    // Folders: the portal on Linux (its file chooser accepts a folder
    // through the picker's directory mode), Qt's folder dialog elsewhere.
    // Clip > Reveal in Project: the clip's media picked out in this
    // project's panel; when this project doesn't have it, in the other open
    // project tab that does (it comes forward), else in the production's
    // project that does (the Production panel opens on it).
    function revealSource(path) {
        if (!path)
            return
        if (path.startsWith("sequence://") || mediaPool.paths().includes(path)) {
            Ui.selectedMedia = path
            Ui.activePanel = "project"
            return
        }
        const tab = project.tabHoldingMedia(path)
        if (tab >= 0) {
            const entry = project.openProjects[tab]
            program.seek(project.switchProjectTab(tab, program.position))
            Ui.selectedMedia = path
            Ui.activePanel = "project"
            Ui.toast(qsTr("Revealed in %1").arg(entry.displayName))
            return
        }
        const owner = production.projectHoldingMedia(path)
        if (owner !== "") {
            Ui.productionReveal = { project: owner, media: path }
            Ui.showPanel("production")
            return
        }
        Ui.toast(qsTr("%1 isn't in any open project").arg(path.split("/").pop()))
    }
    function openFolder(purpose, heading) {
        pendingPurpose = purpose
        folderDialog.title = heading
        folderDialog.open()
    }
    // A folder for whoever asks, handed to `done(path)` (Preferences and
    // Project Settings fields with a Browse… button).
    property var pendingFolderCallback: null
    // A file for whoever asks, handed to `done(path)` (Overlay Settings'
    // Import and Export).
    property var pendingFileCallback: null
    function chooseFile(save, heading, name, filterName, patterns, done) {
        pendingFileCallback = done
        if (save)
            saveFile("fileCallback", heading, name, filterName, patterns)
        else
            openFiles("fileCallback", heading, false, filterName, patterns)
    }
    // Effects panel > Preset Properties on the saved preset at `path`.
    function presetProperties(path) {
        savePresetDialog.openProperties(library.presets.find(p => p.path === path))
    }
    // A preset pack of `paths` (every effect preset when empty).
    function exportPresets(paths) {
        chooseFile(true, qsTr("Export Effect Presets"), paths.length === 1 ? "Preset.a1presets" : "Presets.a1presets",
                   qsTr("Preset packs"), ["*.a1presets"],
                   (file) => library.exportPresetPack(file.endsWith(".a1presets") ? file : file + ".a1presets", paths))
    }
    // Opens the sequence a nest clip plays, on the frame under the playhead
    // when the playhead is over the clip, else on the first frame the clip
    // uses.
    function openNested(clipId) {
        const clip = timeline.clip(clipId)
        const nest = clip && clip.kind === "sequence" ? parseInt(String(clip.path).substring(11)) : 0
        if (!(nest > 0))
            return
        const over = program.position >= clip.start && program.position < clip.start + clip.length
        const inside = Math.max(0, Math.round(clip.inPoint + (over ? program.position - clip.start : 0) * clip.speed))
        timeline.openSequence(nest)
        program.seek(inside)
    }
    // Shift+Enter on the Timeline: step into a selected nested sequence (or
    // one under the playhead); if none is there, move to the next open
    // sequence tab so repeated presses keep navigating through nests/tabs.
    function navigateNestOrSequence() {
        const picked = timeline.selection.find(id => timeline.clipKind(id) === "sequence")
        if (picked) {
            win.openNested(picked)
            return
        }
        const pos = program.position
        const targeted = timeline.targetedTracks || []
        for (const t of targeted) {
            const id = timeline.clipAt(t, pos)
            if (id > 0 && timeline.clipKind(id) === "sequence") {
                win.openNested(id)
                return
            }
        }
        for (const t of timeline.tracks) {
            const id = timeline.clipAt(t.index, pos)
            if (id > 0 && timeline.clipKind(id) === "sequence") {
                win.openNested(id)
                return
            }
        }
        const open = timeline.openSequences
        if (open.length > 1) {
            const cur = open.findIndex(s => s.id === timeline.activeSequence)
            const next = open[(cur + 1 + open.length) % open.length]
            if (next)
                timeline.openSequence(next.id)
        }
    }
    // Each sequence keeps its own playhead: switching tabs returns to where
    // that sequence was left, and one opened for the first time starts at 0.
    // Keyed by project too, since project tabs reuse sequence ids.
    property string playheadKey: ""
    property int playheadSequence: 0
    property var playheads: ({})
    Connections {
        target: timeline
        Component.onCompleted: { win.playheadSequence = timeline.activeSequence; win.playheadKey = project.path + "#" + timeline.activeSequence }
        function onSequencesChanged() {
            const key = project.path + "#" + timeline.activeSequence
            if (key === win.playheadKey)
                return
            const switched = timeline.activeSequence !== win.playheadSequence
            win.playheads[win.playheadKey] = program.position
            win.playheadKey = key
            win.playheadSequence = timeline.activeSequence
            // A project saved or opened under a new path, same sequence: the
            // playhead stays.
            if (switched) {
                program.seek(win.playheads[key] || 0)
                // Two tabs can share the same frame, so no seek signal fires.
                if (Ui.selectionFollowsPlayhead)
                    win.followSelection()
            }
        }
    }
    function importSequenceList(path) {
        const id = timeline.importInterchange(path)
        if (id > 0) {
            mediaPool.moveToBin(["sequence://" + id], Ui.projectBin)
            timeline.openSequence(id)
        }
        return id
    }
    function chooseFolder(heading, done) {
        pendingFolderCallback = done
        openFolder("folderCallback", heading)
    }
    FolderDialog {
        id: folderDialog
        onAccepted: win.picked(win.pendingPurpose, [Ui.localPath(selectedFolder)])
    }
    function openFiles(purpose, heading, multiple, filterName, patterns) {
        if (picker) {
            // macOS's own panel (macfilepicker.h): where to start, and
            // whether folders can be picked too (Import brings one in as a bin).
            if (picker.setDirectory !== undefined) {
                const start = win.isImportPurpose(purpose) ? (prefs.lastImportFolder || "") : ""
                picker.setDirectory(start)
                picker.setChooseDirectories(purpose === "import")
            }
            picker.openFiles(purpose, heading, multiple, filterName, patterns)
            return
        }
        pendingPurpose = purpose
        nativeOpen.title = heading
        nativeOpen.fileMode = multiple ? FileDialog.OpenFiles : FileDialog.OpenFile
        // Reassigning nameFilters makes the macOS panel recompute its allowed
        // content types (a LaunchServices lookup per pattern), so only set them
        // when the filter set actually changes between opens.
        const filters = filterName + " (" + patterns.join(" ") + ")"
        if (filters !== win.nativeOpenFilters) {
            win.nativeOpenFilters = filters
            nativeOpen.nameFilters = [filters, qsTr("All files (*)")]
        }
        // Imports reopen in the last folder imported from, not wherever the
        // system panel last was (often a huge folder that's slow to list).
        const remembered = win.isImportPurpose(purpose) ? (prefs.lastImportFolder || "") : ""
        if (remembered.length > 0)
            nativeOpen.currentFolder = (remembered.startsWith("/") ? "file://" : "file:///") + remembered
        nativeOpen.open()
    }
    property string nativeOpenFilters: ""
    function isImportPurpose(purpose) {
        return purpose === "import" || purpose === "importSequence" || purpose === "properties"
            || purpose === "locate" || purpose === "attachProxy" || purpose.startsWith("ops:replaceFootage:")
    }
    function saveFile(purpose, heading, name, filterName, patterns) {
        if (picker) {
            picker.saveFile(purpose, heading, name, filterName, patterns)
            return
        }
        pendingPurpose = purpose
        nativeSave.title = heading
        // In the folder the name already has, else the project's (it opened
        // at the filesystem root, the bare name taken as /name).
        const slash = name.lastIndexOf("/")
        const folder = slash >= 0 ? name.substring(0, slash)
                     : project.path !== "" ? project.path.substring(0, project.path.lastIndexOf("/")) : ""
        const base = slash >= 0 ? name.substring(slash + 1) : name
        const toUrl = (p) => (p.startsWith("/") ? "file://" : "file:///") + p
        if (folder !== "") {
            nativeSave.currentFolder = toUrl(folder)
            nativeSave.selectedFile = toUrl(folder + "/" + base)
        } else {
            nativeSave.selectedFile = base
        }
        nativeSave.nameFilters = [filterName + " (" + patterns.join(" ") + ")"]
        nativeSave.open()
    }
    function picked(purpose, paths) {
        if (purpose === "fileCallback") {
            const done = win.pendingFileCallback
            win.pendingFileCallback = null
            if (done && paths.length > 0)
                done(paths[0])
        } else if (purpose === "folderCallback") {
            const done = win.pendingFolderCallback
            win.pendingFolderCallback = null
            if (done && paths.length > 0)
                done(paths[0])
        } else if (purpose.startsWith("ops:")) {
            ops.picked(purpose, paths)
        } else if (purpose === "importSequence") {
            // File > Import Image Sequence: the picked still's whole numbered run.
            mediaPool.importFiles(paths.slice(0, 1), Ui.projectBin, 1)
            win.rememberImports(paths.slice(0, 1))
        } else if (purpose === "import" || purpose === "importFolder") {
            // A project file imports its bins, media and sequences into this one.
            const projects = paths.filter(p => project.isProjectFile(p))
            for (const p of projects)
                project.importProjectLater(p, Ui.projectBin, prefs.mediaProjectFolder === true, prefs.mediaAllowDuplicates === true, prefs.mediaHideDependent === true)
            // EDLs, Final Cut Pro XML and AAF become sequences of the project's media.
            const lists = paths.filter(p => !project.isProjectFile(p) && /\.(edl|xml|aaf)$/i.test(p))
            for (const p of lists)
                win.importSequenceList(p)
            const media = paths.filter(p => !project.isProjectFile(p) && !lists.includes(p))
            if (media.length)
                mediaPool.importFiles(media, Ui.projectBin)
            win.rememberImports(paths)
        } else if (purpose === "projectShortcut") {
            Ui.showPanel("project")
            projectPanel.newProjectShortcut(paths[0])
        } else if (purpose === "properties")
            propertiesDialog.openFor(paths[0])
        else if (purpose === "open")
            win.openPath(paths[0])
        else if (purpose === "openTab") {
            if (project.openInNewTab(paths[0], program.position))
                showHome = false
        } else if (purpose === "openReadOnly") {
            if (projectLock.openReadOnly(paths[0]))
                showHome = false
        }
        else if (purpose === "save") {
            mediaPool.setViewState("workspace", Ui.projectWorkspace())
            // Written on a pool thread like Ctrl+S (on a big project the
            // write held the window for tens of ms), unless quitting.
            if (!win.quitting)
                project.saveInBackground(paths[0])
            else if (project.save(paths[0]))
                win.continueQuit()
            else
                win.quitting = false
        } else if (purpose === "saveCopy")
            project.saveCopy(paths[0])
        else if (purpose === "attachProxy")
            proxies.attach(win.pendingProxyFor, paths[0])
        else if (purpose === "srt")
            timeline.importSrt(paths[0])
        else if (purpose === "edl" || purpose === "xml" || purpose === "markers" || purpose === "ale" || purpose === "aaf")
            timeline.exportInterchange(purpose, paths[0]) ? toast.show(qsTr("Saved %1").arg(paths[0].split("/").pop())) : toast.show(qsTr("Couldn't save %1.").arg(paths[0].split("/").pop()))
        else if (purpose === "sequenceIndex")
            sequenceIndexPanel.exportTo(paths[0])
        else if (purpose === "captionsTxt" || purpose === "captionsCsv")
            timeline.exportCaptionsText(paths[0], purpose === "captionsCsv" ? "csv" : "txt", false) ? toast.show(qsTr("Saved %1").arg(paths[0].split("/").pop())) : toast.show(qsTr("Couldn't save the captions."))
        else if (purpose === "srtExport")
            timeline.exportSrt(paths[0]) ? toast.show(qsTr("Saved %1").arg(paths[0].split("/").pop())) : toast.show(qsTr("Couldn't save the captions."))
        else if (purpose === "export")
            win.exportDlg().outputPath = paths[0]
        else if (purpose.startsWith("export:"))
            win.exportDlg().picked(purpose.slice(7), paths)
        else if (purpose.startsWith("frame:"))
            exportFrameDialog.picked(paths)
        else if (purpose.startsWith("quick:"))
            quickExportDialog.picked(paths)
        else if (purpose.startsWith("sequence:"))
            win.dlg(sequenceLoader).picked(purpose.slice(9), paths)
        else if (purpose === "relink")
            project.relinkFromFolderLater(paths[0])
        else if (purpose === "locate")
            project.relinkFileLater(win.pendingLocate, paths[0])
        else if (purpose === "collect")
            project.collectFilesLater(paths[0])
        else if (purpose === "presets")
            for (const p of paths) library.importPremierePresets(p)
        else if (purpose === "look") {
            const look = library.importLook(paths[0])
            if (look !== "")
                Ui.lookImported(look)
        }
        else if (purpose === "transitionGradient")
            Ui.transitionGradientPicked(paths[0])
        else if (purpose === "lumetriCube" || purpose === "lumetriLook")
            lumetriPanel.saveCube(paths[0])
        else if (purpose === "layerFile")
            graphicsPanel.layerFromFile(paths[0])
        else if (purpose === "templateExport")
            library.exportTemplate(paths[0], graphicsPanel.graphicId)
        else if (purpose === "templateInstall") {
            if (library.installTemplate(paths[0]) !== "")
                Ui.showPanel("graphics")
        }
        else if (purpose === "keyboardImport") {
            const name = keymap.importFrom(paths[0])
            toast.show(name !== "" ? qsTr("Imported keyboard shortcuts “%1”").arg(name) : qsTr("That file isn't a keyboard shortcuts preset."))
        }
        else if (purpose === "transcribeModel")
            prefs.set("transcribeModel", paths[0])
        else if (purpose === "labelPreset")
            toast.show(prefs.loadLabelPreset(paths[0]) ? qsTr("Label colors imported.") : qsTr("That file isn't a label color preset."))
        else if (purpose === "keyboardExport")
            keymap.exportTo(paths[0]) ? toast.show(qsTr("Saved %1").arg(paths[0].split("/").pop())) : toast.show(qsTr("Couldn't save the keyboard shortcuts."))
        else if (purpose.startsWith("effectFile:")) {
            // An effect's file (Convolution Reverb's impulse, a matte image)
            // on a clip or a track ("t" before the track): store it and switch the effect
            // over to it.
            const [, id, index, key] = purpose.split(":")
            if (id.startsWith("t")) {
                timeline.setTrackEffectString(Number(id.substring(1)), Number(index), key, paths[0])
                if (key === "impulseFile")
                    timeline.setTrackEffectParam(Number(id.substring(1)), Number(index), "impulse", 6)
            } else {
                timeline.setString(Number(id), Number(index), key, paths[0])
                if (key === "impulseFile")
                    timeline.setParam(Number(id), Number(index), "impulse", 6, program.position)
            }
        }
        else if (purpose === "importGuides")
            programPanel.guides.importGuides(paths[0]) ? toast.show(qsTr("Imported guides from %1").arg(paths[0].split("/").pop()))
                                                       : toast.show(qsTr("There are no guides in %1.").arg(paths[0].split("/").pop()))
        else if (purpose === "exportGuides")
            programPanel.guides.exportGuides(paths[0].endsWith(".guides") ? paths[0] : paths[0] + ".guides")
                ? toast.show(qsTr("Exported the guides.")) : toast.show(qsTr("Couldn't write %1.").arg(paths[0]))
        else if (purpose === "frame")
            program.saveFrameLater(paths[0])   // the toast comes with program.frameSaved
    }
    FileDialog {
        id: nativeOpen
        onAccepted: {
            const paths = selectedFiles.map(u => Ui.localPath(u))
            if (win.isImportPurpose(win.pendingPurpose) && paths.length > 0)
                prefs.set("lastImportFolder", paths[0].substring(0, paths[0].lastIndexOf("/")))
            win.picked(win.pendingPurpose, paths)
        }
    }
    FileDialog {
        id: nativeSave
        fileMode: FileDialog.SaveFile
        onAccepted: win.picked(win.pendingPurpose, [Ui.localPath(selectedFile)])
        // Cancelling the Save dialog from Close > Save must not leave the app
        // believing it's quitting: that would skip the next unsaved prompt.
        onRejected: win.quitting = false
    }
    Connections {
        target: picker
        ignoreUnknownSignals: true
        function onPicked(purpose, paths) {
            if (win.isImportPurpose(purpose) && paths.length > 0)
                prefs.set("lastImportFolder", paths[0].substring(0, paths[0].lastIndexOf("/")))
            win.picked(purpose, paths)
        }
        function onCanceled(purpose) { win.quitting = false }
        function onFailed(purpose, message) {
            win.quitting = false
            toast.show(message)
        }
    }

    // ---- Actions ----------------------------------------------------------------

    readonly property var mediaPatterns: {
        const list = []
        for (const p of ["mp4", "mov", "mkv", "webm", "avi", "m4v", "mts", "m2ts", "mxf", "mpg", "mpeg", "wmv", "flv", "3gp",
                         "mp3", "wav", "flac", "m4a", "aac", "ogg", "opus", "aif", "aiff", "wma", "caf", "bwf",
                         "dv", "m2t", "vob", "png", "jpg", "jpeg", "webp", "gif", "bmp", "tif", "tiff", "svg",
                         "heic", "heif", "avif", "jxl", "tga", "ico", "icns", "psd", "exr", "dpx", "jp2",
                         "a1edit", "braw", "r3d", "dng", "cine"])
            // macOS and Windows match patterns case-insensitively, so the
            // UPPERCASE twins only double the per-file filter cost there; the
            // GTK/portal dialogs on Linux are case-sensitive and need them.
            Qt.platform.os === "linux" ? list.push("*." + p, "*." + p.toUpperCase()) : list.push("*." + p)
        return list
    }
    // File > Import Recent File keeps the last ten files imported.
    function rememberImports(paths) {
        // Only the last ten paths can end up in the list (2,000 imported
        // files made 2M comparisons before the slice).
        const fresh = []
        for (let i = paths.length - 1; i >= 0 && fresh.length < 10; --i) {
            const path = Ui.localPath(paths[i])
            if (!fresh.includes(path))
                fresh.push(path)
        }
        const list = fresh.concat((prefs.recentImports || []).filter(p => !fresh.includes(p)))
        prefs.set("recentImports", list.slice(0, 10))
    }
    // Paths of the project items picked in the Project panel (media only).
    function pickedMedia() {
        const keys = Ui.projectSelection.length > 0 ? Ui.projectSelection : (Ui.selectedMedia !== "" ? [Ui.selectedMedia] : [])
        return keys.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://"))
    }
    // Edit > Remove Unused: project media no sequence uses.
    function removeUnused() {
        const used = timeline.usedMedia()
        const unused = mediaPool.paths().filter(p => !used.includes(p))
        if (unused.length === 0) {
            toast.show(qsTr("Every item in the project is used."))
            return
        }
        confirm.ask(qsTr("Remove %n unused item(s)?", "", unused.length), qsTr("They leave the project; the files stay on disk."),
                    qsTr("Remove"), () => {
                        for (const p of unused)
                            mediaPool.remove(p)
                        Ui.projectSelection = []
                        Ui.selectedMedia = ""
                    })
    }
    // File > Close: the panel in front, or the sequence when it's the timeline.
    function closeActive() {
        if (Ui.activePanel === "timeline") {
            if (timeline.openSequences.length > 1)
                timeline.closeSequence(timeline.activeSequence)
            return
        }
        Ui.closePanel(Ui.activePanel)
        Ui.activePanel = "timeline"
    }
    function openPath(path, modifiers) {
        // General > Projects > Open (+ Alt): with a project already in this
        // window, "Open in new window" starts a second A1Edit for it.
        const how = ((modifiers || 0) & Qt.AltModifier) ? prefs.generalProjectOpenAlt : prefs.generalProjectOpen
        if (how === "window" && (project.path !== "" || project.dirty) && path !== project.path && !scripted) {
            if (prefs.openInNewWindow(path))
                return
        }
        // Parsed and probed on a worker (project.opening meanwhile);
        // onOpenFinished leaves Home.
        if (!project.openLater(path))
            toast.show(qsTr("A project is still opening."))
    }
    Connections {
        target: project
        function onOpenFinished(ok, path) { if (ok) win.showHome = false }
    }
    // `wait`: the file must be on disk when this returns (quitting);
    // otherwise Ctrl+S writes on a pool thread (project.saveFinished).
    // Async results of the commands above (workers report back here).
    property bool crosstalkPending: false
    property var referencePending: null
    Connections {
        target: program
        function onFrameSaved(ok, path) {
            if (win.referencePending && path === win.referencePending.path) {
                if (ok) {
                    Ui.referenceFrame = path
                    Ui.referenceAt = win.referencePending.at
                }
                win.referencePending = null
                return
            }
            toast.show(ok ? qsTr("Saved %1").arg(path.split("/").pop()) : qsTr("Couldn't save the frame."))
        }
    }
    Connections {
        target: clipOps
        function onAutoEqDone(done) {
            if (done > 0)
                toast.show(qsTr("Auto EQ for Speech: %n clip(s) equalized.", "", done))
        }
        function onMixRendered(clipId) {
            toast.show(clipId >= 0 ? qsTr("Mixed to a new track.") : qsTr("Couldn't mix the tracks."))
        }
    }
    Connections {
        target: timeline
        function onLevelEditDone(changed) {
            if (win.crosstalkPending && changed > 0)
                toast.show(qsTr("Separated crosstalk on %n clip(s)", "", changed))
            win.crosstalkPending = false
        }
    }
    function saveProject(as, wait) {
        // A read-only project (the Project panel's lock) saves only as a new file.
        if (!as && project.path !== "" && (ops.projectView().readOnly === true || projectLock.readOnly)) {
            toast.show(qsTr("The project is read-only. Use Save As to keep your changes in a new file."))
            return false
        }
        if (!as && project.path !== "") {
            mediaPool.setViewState("workspace", Ui.projectWorkspace())
            if (wait || win.quitting)
                return project.save()
            project.saveInBackground()
            return true
        }
        saveFile("save", qsTr("Save Project"), project.title + ".a1edit", qsTr("A1Edit project"), ["*.a1edit"])
        return false
    }
    function guardUnsaved(action) {
        if (!project.dirty) {
            action()
            return
        }
        confirm.ask(qsTr("Save changes to %1?").arg(project.title), qsTr("Unsaved changes will be lost."),
                    qsTr("Discard"), action)
    }
    function markIn() {
        if (Ui.activeMonitor === "source") session.markSourceIn()
        else timeline.setInPoint(program.position)
    }
    function markOut() {
        if (Ui.activeMonitor === "source") session.markSourceOut()
        else timeline.setOutPoint(program.position + 1)
    }
    function markOf(which) {
        if (Ui.activeMonitor === "source")
            return which === "in" ? session.sourceIn : session.sourceOut
        return which === "in" ? timeline.inPoint : timeline.outPoint
    }
    // Q and W ripple; Ctrl+Alt+Q and W trim without rippling, leaving a gap.
    function rippleTrimToPlayhead(head, ripple) {
        if (ripple === undefined)
            ripple = true
        const at = program.position
        // A selected clip under the playhead (a voice-over picked on its
        // audio track), as Premiere does; else one on a targeted track,
        // video or audio. It used to take the video target's clip first and
        // ignore the selection, so Q on a selected voice-over trimmed the
        // picture above it instead.
        const under = c => c && c.clipId && c.start < at && c.start + c.length > at
        let id = 0
        for (const s of timeline.selection) {
            if (under(timeline.clip(s))) {
                id = s
                break
            }
        }
        if (!id) {
            for (const t of timeline.targetedTracks) {
                const found = timeline.clipAt(t, at)
                if (found && under(timeline.clip(found))) {
                    id = found
                    break
                }
            }
        }
        if (!id)
            return
        const clip = timeline.clip(id)
        const delta = head ? at - clip.start : at - (clip.start + clip.length)
        if (timeline.trimClip(id, head, delta, ripple)) {
            if (head && ripple)
                program.seek(clip.start)
            return
        }
        // A ripple the sync-locked tracks can't follow (picture running on
        // across the edit above a voice-over) used to do nothing at all:
        // the clip is still cut at the playhead, leaving a gap, and says why.
        if (ripple && timeline.trimClip(id, head, delta, false))
            toast.show(qsTr("Trimmed without rippling: sync-locked tracks have clips across the edit. Turn off their Sync Lock to ripple."))
    }
    // Alt+, and Alt+.: slide each selected clip (once per link) by frames.
    function slideSelection(frames) {
        const seen = {}
        for (const id of timeline.selection) {
            const c = timeline.clip(id)
            if (c.link && seen[c.link])
                continue
            seen[c.link || ("c" + id)] = true
            timeline.slideClip(id, frames)
        }
    }
    // Use the same visual center as the monitor handles, including a
    // graphic's content offset and rotation about a custom anchor.
    function centerInFrame() {
        const ids = timeline.selection.filter(id => timeline.clipIsVideo(id))
        timeline.beginGesture()
        try {
            for (const id of ids) {
                const clip = timeline.clip(id)
                const frame = Math.max(clip.start, Math.min(clip.start + clip.length - 1, program.position))
                const b = timeline.clipBounds(id, frame, prefs.mediaScaling === "fit")
                if (!b.valid || b.motionIndex < 0)
                    continue
                const angle = b.rotation * Math.PI / 180
                const dx = (b.bx || 0) - b.ax, dy = (b.by || 0) - b.ay
                const x = -b.ax - Math.cos(angle) * dx + Math.sin(angle) * dy
                const y = -b.ay - Math.sin(angle) * dx - Math.cos(angle) * dy
                timeline.setParams(id, b.motionIndex, { x: x, y: y }, frame, qsTr("Center in Frame"))
            }
        } finally {
            timeline.endGesture()
        }
    }
    function nudgeTrack(rows) {
        const ids = timeline.selection
        const video = ids.find(id => timeline.clipIsVideo(id))
        const group = video === undefined ? ids : timeline.dragGroup(video)
        timeline.moveClips(group, 0, rows, true)
    }
    // Nudge Selected Object: the picked Graphics Studio layers, else the
    // selected clip's Motion position. Only while the Program Monitor or
    // Graphics Studio has focus, unless asked directly (any = true).
    function nudgeObject(dx, dy, any) {
        if (!any && Ui.activePanel !== "program" && Ui.activePanel !== "graphics")
            return false
        return graphicsPanel.nudgeLayers(dx, dy) || programPanel.nudgeMotion(dx, dy)
    }
    function selectAdjacentClip(forward) {
        timeline.selectAdjacent(program.position, forward)
        const ids = timeline.selection
        if (ids.length > 0) {
            program.pause()
            program.seek(Math.min(...ids.map(id => timeline.clip(id).start)))
        }
    }
    // Ctrl/Alt with = and -: every video or audio track a step taller or shorter.
    function scaleTrackHeights(video, factor) {
        for (const t of timeline.tracks.filter(t => t.video === video)) {
            const now = t.height > 0 ? t.height : prefs.timelineTrackHeight
            timeline.setTrackHeight(t.index, Math.round(factor > 1 ? Math.max(now + 4, now * factor) : Math.min(now - 4, now * factor)))
        }
    }
    // [ and ]: the selected audio clips' Volume, a dB at a time (Shift: the
    // Large Volume Adjustment from Preferences > Audio).
    function nudgeClipVolume(db) {
        const ids = timeline.selection.filter(id => !timeline.clipIsVideo(id))
        if (ids.length === 0) {
            toast.show(qsTr("Select an audio clip to change its volume."))
            return
        }
        timeline.setAudioLevel(ids, db, true)
    }
    function workspaceSlot(index) {
        const all = Ui.menuWorkspaces
        if (index < all.length)
            win.switchWorkspace(all[index].id)
    }
    // Copy and Paste work on keyframes while Effect Controls is in front
    // with keyframes picked, on clips otherwise.
    function copy() {
        // Words picked in the Text panel's transcript: the clips under them.
        if (Ui.activePanel === "text" && textPanel.copyTranscriptSelection())
            return
        // Band keys picked on the Timeline: copied as keyframes, for Paste
        // at the playhead on the picked clip, as Premiere does.
        if (Ui.activePanel === "timeline" && Ui.selectedKeys.some(k => k.band)) {
            const list = []
            for (const k of Ui.selectedKeys.filter(k => k.band)) {
                const c = timeline.clip(k.clipId)
                const fx = c && c.effects ? c.effects.find(e => e.index === k.index) : null
                const p = fx ? fx.params.find(q => q.key === k.key) : null
                const key = p ? p.keys.find(x => Math.abs(x.frame - k.frame) < 0.5) : null
                if (key)
                    list.push({ type: fx.type, index: fx.index, key: p.key, frame: key.frame, value: key.value, interpolation: key.interpolation })
            }
            if (list.length > 0) {
                const first = Math.min(...list.map(k => k.frame))
                Ui.keyClipboard = list.map(k => ({ type: k.type, index: k.index, key: k.key, offset: k.frame - first, value: k.value, interpolation: k.interpolation }))
                Ui.keyClipboardBand = true
                project.noteInternalCopy()
                toast.show(qsTr("Copied %n keyframe(s)", "", list.length))
                return
            }
        }
        if (Ui.activePanel === "effectControls" && Ui.selectedKeys.length > 0) {
            const first = Math.min(...Ui.selectedKeys.map(k => k.frame))
            Ui.keyClipboardBand = false
            Ui.keyClipboard = Ui.selectedKeys.map(k => ({ type: k.type, index: k.index, key: k.key, offset: k.frame - first,
                                                           value: k.value, interpolation: k.interpolation }))
            project.noteInternalCopy()
            toast.show(qsTr("Copied %n keyframe(s)", "", Ui.keyClipboard.length))
            return
        }
        // One effect picked in Effect Controls: Paste puts it on every
        // selected clip.
        const picked = effectControlsPanel.selectedEffect
        const indexes = picked ? effectControlsPanel.pickedIndexes() : []
        if (Ui.activePanel === "effectControls" && picked && timeline.copyEffects(picked.clipId, indexes.length > 0 ? indexes : [picked.index])) {
            project.noteInternalCopy()
            toast.show(indexes.length > 1 ? qsTr("Copied %n effect(s)", "", indexes.length) : qsTr("Copied the effect"))
            return
        }
        if (timeline.copySelection())
            project.noteInternalCopy()
        ops.copyMarkers()
    }
    function interpolateKeys(kind) {
        for (const k of Ui.selectedKeys)
            if (k.clipId !== undefined && k.key !== undefined)
                timeline.setKeyInterpolation(k.clipId, k.index, k.key, k.frame, kind)
    }
    function paste() {
        if (Ui.activePanel === "text" && textPanel.pasteTranscript())
            return
        // The Project panel (or a bin) takes files or an image, never clips.
        if (win.activeBin()) {
            win.pasteIntoProject()
            return
        }
        // Newer image or local file URLs copied outside A1Edit take precedence
        // on Timeline / Program Monitor without clearing Timeline's clipboard.
        if ((Ui.activePanel === "timeline" || Ui.activePanel === "program") && project.hasNewerClipboardMedia()) {
            if (win.pasteIntoProject())
                return
        }
        // Band keys copied on the Timeline go back on the picked clip under
        // the playhead (else the first picked): of a linked pair, the one
        // with the copied effect (Volume keys go to the audio).
        if (Ui.activePanel === "timeline" && Ui.keyClipboardBand && Ui.keyClipboard.length > 0 && timeline.selection.length > 0) {
            const type = Ui.keyClipboard[0].type
            const clips = timeline.selection.map(id => ({ id: id, c: timeline.clip(id) })).filter(p => !!p.c)
            const fits = clips.filter(p => (p.c.effects || []).some(e => e.type === type))
            const pool = fits.length > 0 ? fits : clips
            const under = pool.find(p => program.position >= p.c.start && program.position < p.c.start + p.c.length)
            const target = under || pool[0]
            if (target && timeline.pasteKeys(target.id, Ui.keyClipboard, program.position))
                return
        }
        if (Ui.activePanel === "effectControls" && Ui.keyClipboard.length > 0) {
            const target = timeline.selection.find(id => timeline.clipIsVideo(id)) || timeline.selection[0]
            if (target)
                timeline.pasteKeys(target, Ui.keyClipboard, program.position)
            return
        }
        if (timeline.hasEffectClipboard() && timeline.selection.length > 0) {
            timeline.pasteEffects(timeline.selection)
            return
        }
        const at = program.position
        if (timeline.paste(at, false, prefs.timelinePasteToTargets !== false)) {
            ops.pasteMarkers(at)
            return
        }
        // #82: Paste clipboard image or local file URLs into the Timeline / Program Monitor.
        if (Ui.activePanel === "timeline" || Ui.activePanel === "program")
            win.pasteIntoProject()
    }
    function pasteIntoProject() {
        const onTimeline = Ui.activePanel === "timeline" || Ui.activePanel === "program"
        const pasted = project.pasteClipboard(Ui.projectBin, onTimeline)
        if (pasted.kind === "image" && pasted.path) {
            if (onTimeline)
                timeline.placeMedia(pasted.path, program.position, -1, false, -1, -1, 0, 1)
            toast.show(qsTr("Pasted image from clipboard."))
            return true
        }
        if (pasted.kind === "files") {
            const paths = pasted.paths || []
            const importedCount = pasted.importedCount || 0
            if (onTimeline && paths.length > 0) {
                const startFrame = program.position
                mediaPool.addBatchLater(paths, Ui.projectBin, (joined) => {
                    const ready = typeof joined === "string" && joined.length > 0 ? joined.split("\n") : []
                    if (ready.length === 0)
                        return
                    timeline.beginGesture()
                    let at = startFrame
                    for (const path of ready) {
                        const ids = timeline.placeMedia(path, at, -1, false, -1, -1, 0, 1)
                        const first = ids && ids.length > 0 ? timeline.clip(ids[0]) : null
                        if (first)
                            at = first.start + first.length
                    }
                    timeline.endGesture()
                    toast.show(qsTr("Pasted %1 file(s) from clipboard.").arg(ready.length))
                })
                return true
            }
            const total = paths.length + importedCount
            if (total > 0) {
                toast.show(qsTr("Imported %1 file(s) from clipboard.").arg(total))
                return true
            }
        }
        return false
    }
    // The Project panel or a bin panel while it's the active panel, else null:
    // edit commands work on its items there, never on the sequence's clips.
    function activeBin() {
        const id = Ui.activePanel
        return id === "project" ? projectPanel : String(id).startsWith("bin:") ? (Ui.panelItems[id] || null) : null
    }
    // Multi-camera cut: the multicam clip under the playhead switches to
    // `angle` from here on, while playing or stopped.
    function cutToAngle(angle) {
        const id = timeline.multicamClipAt(program.position)
        if (!id)
            return
        const angles = timeline.multicamAngles(id, program.position)
        if (angle < angles.length)
            timeline.switchAngle(id, program.position, angle)
    }
    function deleteSelection(ripple) {
        // Markers picked on the ruler (and no clips): Delete clears them.
        if (Ui.activePanel === "timeline" && Ui.pickedMarkers.length > 0 && timeline.selection.length === 0) {
            timeline.beginGesture()
            for (const f of Ui.pickedMarkers)
                timeline.removeMarker(f)
            timeline.endGesture()
            Ui.pickedMarkers = []
            return
        }
        if (Ui.activePanel === "timeline" && Ui.selectedCaption && timeline.selection.length === 0) {
            timeline.removeCaption(Ui.selectedCaption)
            Ui.selectedCaption = 0
            return
        }
        // A picked mask goes first, from Effect Controls or the Program
        // Monitor, as Premiere's Delete does.
        if ((Ui.activePanel === "effectControls" || Ui.activePanel === "program") && Ui.selectedKeys.length === 0 && Ui.maskClip > 0
                && timeline.masksOf(Ui.maskClip, Ui.maskEffect).indexOf(Ui.maskSlot) >= 0
                && effectControlsPanel.deleteMask(Ui.maskClip, Ui.maskEffect, Ui.maskSlot))
            return
        if (Ui.activePanel === "effectControls" && Ui.selectedKeys.length === 0 && effectControlsPanel.removeSelectedEffect())
            return
        // Effects deletes its own picked item or nothing, never clips.
        if (Ui.activePanel === "effects") {
            effectsPanel.deletePicked()
            return
        }
        if (Ui.activePanel === "text" && textPanel.cutTranscriptSelection())
            return
        if (Ui.activePanel === "effectControls" && Ui.selectedKeys.length > 0) {
            const byClip = {}
            for (const k of Ui.selectedKeys)
                (byClip[k.clipId] = byClip[k.clipId] || []).push({ index: k.index, key: k.key, frame: k.frame })
            for (const id in byClip)
                timeline.deleteKeys(parseInt(id), byClip[id])
            Ui.selectedKeys = []
            return
        }
        // Keys picked on a clip's rubber band go before the clip does.
        if (Ui.activePanel === "timeline" && Ui.selectedKeys.some(k => k.band)) {
            const byClip = {}
            for (const k of Ui.selectedKeys.filter(k => k.band))
                (byClip[k.clipId] = byClip[k.clipId] || []).push({ index: k.index, key: k.key, frame: k.frame })
            for (const id in byClip)
                timeline.deleteKeys(parseInt(id), byClip[id])
            Ui.selectedKeys = []
            return
        }
        if (Ui.selectedGap && Ui.activePanel === "timeline" && timeline.selection.length === 0) {
            timeline.rippleDeleteGap(Ui.selectedGap.track, Ui.selectedGap.start)
            Ui.selectedGap = null
            return
        }
        if (Ui.selectedTransitions.length > 0 && Ui.activePanel === "timeline") {
            timeline.clearTransitions(Ui.selectedTransitions)
            Ui.selectedTransitions = []
            Ui.selectedTransition = null
            return
        }
        if (Ui.selectedTransition && Ui.activePanel === "timeline") {
            timeline.setClipTransition(Ui.selectedTransition.clipId, Ui.selectedTransition.head, 0, "")
            Ui.selectedTransition = null
            return
        }
        if (win.activeBin()) {
            removeProjectItem()
            return
        }
        const hadSelection = timeline.selection.length > 0
        if (timeline.deleteSelection(ripple) && hadSelection && Ui.isClipMaskTool(Ui.tool) && timeline.selection.length === 0)
            Ui.tool = "select"
    }
    function removeProjectItem() {
        const keys = Ui.projectSelection.length > 0 ? Ui.projectSelection : (Ui.selectedMedia !== "" ? [Ui.selectedMedia] : [])
        if (keys.length > 0 && !projectPanel.editable())
            return
        for (const key of keys) {
            if (key.startsWith("search:"))
                projectPanel.removeSearchBin(key)
            else if (key.startsWith("shortcut:"))
                projectPanel.removeShortcut(key)
            else if (key.startsWith("textstyle:"))
                timeline.deleteTextStyle(parseInt(key.substring(10)))
            else if (key.startsWith("sequence://"))
                timeline.deleteSequence(parseInt(key.substring(11)))
            else if (key.startsWith("bin:"))
                mediaPool.deleteBin(parseInt(key.substring(4)))
            else if (key.startsWith("subclip://"))
                mediaPool.removeSubclip(key)
            else
                mediaPool.remove(key)
        }
        Ui.selectedMedia = ""
        Ui.projectSelection = []
    }
    function play(player) { player.togglePlay() }
    // New Item: synthetic clips land at the playhead on the targeted tracks.
    // New Item: its Video Settings first (and the leader's setup).
    function addItem(kind) { win.dlg(newItemLoader).openFor(kind) }

    EditorOps { id: ops; confirm: confirm; prompt: prompt }
    // Screen recording and workflow commands, and the Command Palette.
    ScreenCommands { id: screenCommands; registry: commands; toast: toast; host: win }
    CollabCommands { id: collabCommands; registry: commands; toast: toast; host: win; prompt: prompt }

    // ---- Command registry ---------------------------------------------------------
    // Every command the app can run: menus show its key, the keymap lets the
    // user remap it, and Keyboard Shortcuts lists it.

    QtObject {
        id: commands
        readonly property var list: [
            // File
            { id: "file.newProject", label: qsTr("New Project"), category: qsTr("File"), keys: ["Ctrl+Alt+N"], run: () => win.guardUnsaved(() => { project.newProject(); session.loadSource(""); win.showHome = false }) },
            { id: "file.newSequence", label: qsTr("New Sequence…"), category: qsTr("File"), keys: ["Ctrl+N"], run: () => win.dlg(sequenceLoader).openNew() },
            // General > When Opening a Project: the Open dialog, or Home first.
            { id: "file.open", label: qsTr("Open Project…"), category: qsTr("File"), keys: ["Ctrl+O"],
              run: () => win.guardUnsaved(() => { if (prefs.generalOpenProject === "home" && !win.showHome) win.showHome = true
                                                  else win.openFiles("open", qsTr("Open Project"), false, qsTr("A1Edit project"), ["*.a1edit", "*.pcro"]) }) },
            { id: "file.openInNewTab", label: qsTr("Open in New Project Tab…"), category: qsTr("File"), keys: [],
              run: () => win.openFiles("openTab", qsTr("Open in New Project Tab"), false, qsTr("A1Edit project"), ["*.a1edit", "*.pcro"]) },
            { id: "file.newProjectTab", label: qsTr("New Project Tab"), category: qsTr("File"), keys: [],
              run: () => { project.newProjectTab(program.position); win.showHome = false } },
            { id: "file.openReadOnly", label: qsTr("Open Project Read-Only…"), category: qsTr("File"), keys: [],
              run: () => win.guardUnsaved(() => win.openFiles("openReadOnly", qsTr("Open Project Read-Only"), false, qsTr("A1Edit project"), ["*.a1edit", "*.pcro"])) },
            { id: "file.closeProject", label: qsTr("Close Project"), category: qsTr("File"), keys: ["Ctrl+Shift+W"], run: () => win.guardUnsaved(() => { project.newProject(); session.loadSource(""); win.showHome = true }) },
            { id: "file.save", label: qsTr("Save"), category: qsTr("File"), keys: ["Ctrl+S"], run: () => win.saveProject(false) },
            { id: "file.saveAs", label: qsTr("Save As…"), category: qsTr("File"), keys: ["Ctrl+Shift+S"], run: () => win.saveProject(true) },
            { id: "file.saveCopy", label: qsTr("Save a Copy…"), category: qsTr("File"), keys: ["Ctrl+Alt+S"], run: () => win.saveFile("saveCopy", qsTr("Save a Copy"), project.title + " copy.a1edit", qsTr("A1Edit project"), ["*.a1edit"]) },
            { id: "file.linkMedia", label: qsTr("Link Media…"), category: qsTr("File"), keys: [], run: () => linkDialog.open() },
            { id: "file.projectManager", label: qsTr("Project Manager…"), category: qsTr("File"), keys: [],
              run: () => win.openFolder("collect", qsTr("Project Manager: collect the project and its media into…")) },
            { id: "file.import", label: qsTr("Import…"), category: qsTr("File"), keys: ["Ctrl+I"], run: () => win.openFiles("import", qsTr("Import"), true, qsTr("Media"), win.mediaPatterns) },
            { id: "file.searchGifs", label: qsTr("Search GIFs (KLIPY)…"), category: qsTr("File"), keys: [], run: () => Ui.ensurePanel("gifs").open() },
            { id: "file.importSequence", label: qsTr("Import Image Sequence..."), category: qsTr("File"), keys: [],
              run: () => win.openFiles("importSequence", qsTr("Import Image Sequence"), false, qsTr("Numbered stills"), ["*.png", "*.jpg", "*.jpeg", "*.tif", "*.tiff", "*.bmp", "*.webp", "*.exr", "*.dpx", "*.tga"]) },
            { id: "file.importFolder", label: qsTr("Import Folder…"), category: qsTr("File"), keys: ["Ctrl+Alt+I"], run: () => win.openFolder("importFolder", qsTr("Import a folder as a bin")) },
            { id: "file.export", label: qsTr("Export Media…"), category: qsTr("File"), keys: ["Ctrl+M"], run: () => win.exportDlg().open() },
            { id: "file.exportFrame", label: qsTr("Export Frame…"), category: qsTr("File"), keys: ["Ctrl+Shift+E"], enabled: () => timeline.duration > 0,
              run: () => exportFrameDialog.openAt(program.position) },
            { id: "file.close", label: qsTr("Close"), category: qsTr("File"), keys: ["Ctrl+W"], run: () => win.closeActive() },
            { id: "file.closeAll", label: qsTr("Close All Projects"), category: qsTr("File"), keys: [],
              run: () => win.guardUnsaved(() => { project.newProject(); session.loadSource(""); win.showHome = true }) },
            { id: "file.saveAll", label: qsTr("Save All"), category: qsTr("File"), keys: [], run: () => win.saveProject(false) },
            { id: "file.revert", label: qsTr("Revert"), category: qsTr("File"), keys: [], enabled: () => project.path !== "" && project.dirty,
              run: () => confirm.ask(qsTr("Revert to the saved project?"), qsTr("Changes since the last save will be lost."), qsTr("Revert"), () => { if (!project.openLater(project.path)) toast.show(qsTr("A project is still opening.")) }) },
            { id: "file.newBinFromSelection", label: qsTr("Bin From Selection"), category: qsTr("File"), keys: [],
              enabled: () => Ui.projectSelection.filter(k => !k.startsWith("bin:")).length > 0,
              run: () => {
                  const keys = Ui.projectSelection.filter(k => !k.startsWith("bin:"))
                  const bin = mediaPool.newBin(qsTr("Bin %1").arg(keys.length > 0 ? keys[0].split("/").pop() : ""), Ui.projectBin)
                  mediaPool.moveToBin(keys, bin)
              } },
            { id: "file.propertiesFile", label: qsTr("Get Properties for File…"), category: qsTr("File"), keys: [],
              run: () => win.openFiles("properties", qsTr("Get Properties for"), false, qsTr("Media"), win.mediaPatterns) },
            { id: "file.propertiesSelection", label: qsTr("Get Properties for Selection"), category: qsTr("File"), keys: ["Ctrl+Shift+H"],
              enabled: () => win.pickedMedia().length > 0 || timeline.selection.some(id => timeline.clipKind(id) === "media"),
              run: () => {
                  const id = timeline.selection.find(id => timeline.clipKind(id) === "media")
                  propertiesDialog.openFor(Ui.activePanel !== "timeline" && win.pickedMedia().length > 0 ? win.pickedMedia()[0] : id ? timeline.clipPath(id) : win.pickedMedia()[0])
              } },
            { id: "file.quit", label: qsTr("Exit"), category: qsTr("File"), keys: ["Ctrl+Q"], run: () => win.close() },
            // Edit
            { id: "edit.undo", label: qsTr("Undo"), category: qsTr("Edit"), keys: ["Ctrl+Z"], enabled: () => timeline.canUndo || Ui.drawnPoints > 0 || Ui.maskDrawClip > 0,
              // A path being drawn gives back its last point first; with none left, the pen is put down.
              run: () => { if (Ui.drawnPoints > 0) Ui.drawUndo(); else if (Ui.maskDrawClip > 0) Ui.maskDrawClip = 0; else timeline.undo() } },
            { id: "edit.undoSelection", label: qsTr("Undo Selection"), category: qsTr("Edit"), keys: ["Ctrl+Alt+Z"], enabled: () => timeline.canUndoSelection(), run: () => timeline.undoSelection() },
            { id: "edit.redoSelection", label: qsTr("Redo Selection"), category: qsTr("Edit"), keys: ["Ctrl+Alt+Shift+Z"], enabled: () => timeline.canRedoSelection(), run: () => timeline.redoSelection() },
            { id: "edit.redo", label: qsTr("Redo"), category: qsTr("Edit"), keys: ["Ctrl+Shift+Z", "Ctrl+Y"], enabled: () => timeline.canRedo || Ui.drawnUndone > 0,
              run: () => { if (Ui.drawnUndone > 0) Ui.drawRedo(); else timeline.redo() } },
            { id: "edit.cut", label: qsTr("Cut"), category: qsTr("Edit"), keys: ["Ctrl+X"], enabled: () => !win.activeBin() && (timeline.selection.length > 0 || (Ui.activePanel === "text" && textPanel.transcriptPicked)),
              run: () => {
                  if (Ui.activePanel === "text" && textPanel.cutTranscriptToClipboard())
                      return
                  ops.copyMarkers()
                  const hadSelection = timeline.selection.length > 0
                  if (timeline.cutSelection(false)) {
                      project.noteInternalCopy()
                      if (hadSelection && Ui.isClipMaskTool(Ui.tool) && timeline.selection.length === 0)
                          Ui.tool = "select"
                  }
              } },
            { id: "edit.copy", label: qsTr("Copy"), category: qsTr("Edit"), keys: ["Ctrl+C"], enabled: () => !win.activeBin() && (timeline.selection.length > 0 || Ui.selectedKeys.length > 0 || (Ui.activePanel === "text" && textPanel.transcriptPicked)), run: () => win.copy() },
            { id: "edit.copyFrame", label: qsTr("Copy Frame"), category: qsTr("Edit"), keys: [],
              run: () => { if (program.copyFrameToClipboard()) toast.show(qsTr("Copied current frame to clipboard.")) } },
            { id: "edit.paste", label: qsTr("Paste"), category: qsTr("Edit"), keys: ["Ctrl+V"], run: () => win.paste() },
            { id: "edit.pasteInsert", label: qsTr("Paste Insert"), category: qsTr("Edit"), keys: ["Ctrl+Shift+V"], enabled: () => !win.activeBin(), run: () => { const at = program.position; if (timeline.paste(at, true, prefs.timelinePasteToTargets !== false)) ops.pasteMarkers(at) } },
            { id: "edit.pasteMask", label: qsTr("Paste Mask"), category: qsTr("Edit"), keys: [], enabled: () => timeline.hasCopiedMask() && timeline.selection.some(id => timeline.clipIsVideo(id)),
              run: () => { const n = timeline.pasteMaskOnClips(timeline.selection); if (n > 0) Ui.toast(qsTr("Pasted the mask on %n clip(s).", "", n)) } },
            { id: "edit.pasteAttributes", label: qsTr("Paste Attributes…"), category: qsTr("Edit"), keys: ["Ctrl+Alt+V"], enabled: () => !win.activeBin() && timeline.selection.length > 0 && timeline.hasClipboard(), run: () => pasteAttributesDialog.openNow() },
            { id: "edit.clear", label: qsTr("Clear"), category: qsTr("Edit"), keys: ["Delete", "Backspace"], run: () => win.deleteSelection(false) },
            { id: "edit.rippleDelete", label: qsTr("Ripple Delete"), category: qsTr("Edit"), keys: ["Shift+Delete", "Alt+Backspace"], run: () => win.deleteSelection(true) },
            { id: "edit.duplicate", label: qsTr("Duplicate"), category: qsTr("Edit"), keys: ["Ctrl+Shift+/"], enabled: () => !win.activeBin() && timeline.selection.length > 0,
              // The copy lands right after the selection, on the same tracks.
              run: () => {
                  const clips = timeline.selection.map(id => timeline.clip(id)).filter(c => c && c.length > 0)
                  if (clips.length === 0)
                      return
                  const from = Math.min(...clips.map(c => c.start))
                  const to = Math.max(...clips.map(c => c.start + c.length))
                  timeline.duplicateClips(timeline.selection, to - from, 0)
              } },
            { id: "edit.selectAll", label: qsTr("Select All"), category: qsTr("Edit"), keys: ["Ctrl+A"], run: () => win.selectAllHere() },
            { id: "edit.selectMatching", label: qsTr("Select All Matching"), category: qsTr("Edit"), keys: [], enabled: () => timeline.selection.length > 0, run: () => timeline.selectAllMatching() },
            { id: "select.track", label: qsTr("Select All on Targeted Track"), category: qsTr("Edit"), keys: [],
              run: () => { const t = timeline.videoTarget >= 0 ? timeline.videoTarget : timeline.audioTarget; if (t >= 0) timeline.selectTrack(t) } },
            { id: "select.allVideo", label: qsTr("Select All Video Clips"), category: qsTr("Edit"), keys: [], run: () => { Ui.selectedTransitions = []; Ui.selectedTransition = null; timeline.selectAllVideo() } },
            { id: "select.allAudio", label: qsTr("Select All Audio Clips"), category: qsTr("Edit"), keys: [], run: () => { Ui.selectedTransitions = []; Ui.selectedTransition = null; timeline.selectAllAudio() } },
            { id: "select.allTransitions", label: qsTr("Select All Transitions"), category: qsTr("Edit"), keys: [],
              run: () => { const list = timeline.transitionsOnTrack(-1); timeline.clearSelection(); Ui.selectedTransitions = list; Ui.selectedTransition = list.length > 0 ? list[0] : null; if (list.length > 0) toast.show(qsTr("Selected %1 transition(s).").arg(list.length)) } },
            { id: "select.transitionsOnTrack", label: qsTr("Select Transitions on Targeted Track"), category: qsTr("Edit"), keys: [],
              run: () => { const t = timeline.videoTarget >= 0 ? timeline.videoTarget : timeline.audioTarget; const list = t >= 0 ? timeline.transitionsOnTrack(t) : []; timeline.clearSelection(); Ui.selectedTransitions = list; Ui.selectedTransition = list.length > 0 ? list[0] : null; if (list.length > 0) toast.show(qsTr("Selected %1 transition(s) on track.").arg(list.length)) } },
            { id: "select.nextGap", label: qsTr("Select Next Gap"), category: qsTr("Sequence"), keys: [],
              run: () => { const g = timeline.stepGap(program.position, true); if (g.start !== undefined) { timeline.clearSelection(); Ui.selectedGap = timelinePanel.makeGap(g.track, g, false); program.seek(g.start) } } },
            { id: "select.previousGap", label: qsTr("Select Previous Gap"), category: qsTr("Sequence"), keys: [],
              run: () => { const g = timeline.stepGap(program.position, false); if (g.start !== undefined) { timeline.clearSelection(); Ui.selectedGap = timelinePanel.makeGap(g.track, g, false); program.seek(g.start) } } },
            { id: "edit.deselectAll", label: qsTr("Deselect All"), category: qsTr("Edit"), keys: ["Ctrl+Shift+A"],
              run: () => { const bin = win.activeBin(); if (bin) { bin.setSelection([]); return } Ui.selectedTransitions = []; Ui.selectedTransition = null; Ui.selectedGap = null; timeline.clearSelection() } },
            // ---- Menus, project panel and workspaces (see EditorOps.qml) ----
            // View: each acts on the active monitor, as Premiere's View menu does.
            { id: "view.resolutionEighth", label: qsTr("Playback Resolution: 1/8"), category: qsTr("View"), keys: [], run: () => Ui.player().resolution = 8 },
            { id: "view.resolutionSixteenth", label: qsTr("Playback Resolution: 1/16"), category: qsTr("View"), keys: [], run: () => Ui.player().resolution = 16 },
            { id: "view.pausedFull", label: qsTr("Paused Resolution: Full"), category: qsTr("View"), keys: [], run: () => Ui.player().pausedResolution = 1 },
            { id: "view.pausedHalf", label: qsTr("Paused Resolution: 1/2"), category: qsTr("View"), keys: [], run: () => Ui.player().pausedResolution = 2 },
            { id: "view.pausedQuarter", label: qsTr("Paused Resolution: 1/4"), category: qsTr("View"), keys: [], run: () => Ui.player().pausedResolution = 4 },
            { id: "view.pausedEighth", label: qsTr("Paused Resolution: 1/8"), category: qsTr("View"), keys: [], run: () => Ui.player().pausedResolution = 8 },
            { id: "view.pausedSixteenth", label: qsTr("Paused Resolution: 1/16"), category: qsTr("View"), keys: [], run: () => Ui.player().pausedResolution = 16 },
            { id: "view.highQuality", label: qsTr("High Quality Playback"), category: qsTr("View"), keys: [], run: () => Ui.player().highQuality = !Ui.player().highQuality },
            { id: "view.transparencyGrid", label: qsTr("Show Transparency Grid"), category: qsTr("View"), keys: [], run: () => ops.monitor().transparencyGrid = !ops.monitor().transparencyGrid },
            { id: "view.displayComposite", label: qsTr("Display Mode: Composite Video"), category: qsTr("View"), keys: [], run: () => ops.monitor().displayMode = "composite" },
            { id: "view.displayAlpha", label: qsTr("Display Mode: Alpha"), category: qsTr("View"), keys: [], run: () => ops.monitor().displayMode = "alpha" },
            { id: "view.displayAllScopes", label: qsTr("Display Mode: All Scopes"), category: qsTr("View"), keys: [], run: () => ops.programDisplay("allScopes") },
            { id: "view.displayVectorscope", label: qsTr("Display Mode: Vectorscope"), category: qsTr("View"), keys: [], run: () => ops.programDisplay("vectorscope") },
            { id: "view.displayWaveform", label: qsTr("Display Mode: YC Waveform"), category: qsTr("View"), keys: [], run: () => ops.programDisplay("ycWaveform") },
            { id: "view.displayYcbcrParade", label: qsTr("Display Mode: YCbCr Parade"), category: qsTr("View"), keys: [], run: () => ops.programDisplay("ycbcrParade") },
            { id: "view.displayRgbParade", label: qsTr("Display Mode: RGB Parade"), category: qsTr("View"), keys: [], run: () => ops.programDisplay("rgbParade") },
            { id: "view.displayVectWaveYcbcr", label: qsTr("Display Mode: Vect/YC Wave/YCbCr Parade"), category: qsTr("View"), keys: [], run: () => ops.programDisplay("vectWaveYcbcr") },
            { id: "view.displayVectWaveRgb", label: qsTr("Display Mode: Vect/YC Wave/RGB Parade"), category: qsTr("View"), keys: [], run: () => ops.programDisplay("vectWaveRgb") },
            { id: "view.magnifyFit", label: qsTr("Magnification: Fit"), category: qsTr("View"), keys: [], run: () => ops.monitor().setZoom(0) },
            { id: "view.magnify10", label: qsTr("Magnification: 10%"), category: qsTr("View"), keys: [], run: () => ops.monitor().setZoom(0.1) },
            { id: "view.magnify25", label: qsTr("Magnification: 25%"), category: qsTr("View"), keys: [], run: () => ops.monitor().setZoom(0.25) },
            { id: "view.magnify50", label: qsTr("Magnification: 50%"), category: qsTr("View"), keys: [], run: () => ops.monitor().setZoom(0.5) },
            { id: "view.magnify75", label: qsTr("Magnification: 75%"), category: qsTr("View"), keys: [], run: () => ops.monitor().setZoom(0.75) },
            { id: "view.magnify100", label: qsTr("Magnification: 100%"), category: qsTr("View"), keys: [], run: () => ops.monitor().setZoom(1) },
            { id: "view.magnify150", label: qsTr("Magnification: 150%"), category: qsTr("View"), keys: [], run: () => ops.monitor().setZoom(1.5) },
            { id: "view.magnify200", label: qsTr("Magnification: 200%"), category: qsTr("View"), keys: [], run: () => ops.monitor().setZoom(2) },
            { id: "view.magnify400", label: qsTr("Magnification: 400%"), category: qsTr("View"), keys: [], run: () => ops.monitor().setZoom(4) },
            // Clip
            { id: "clip.replaceFootage", label: qsTr("Replace Footage…"), category: qsTr("Clip"), keys: [], enabled: () => ops.pickedMedia().length === 1,
              run: () => win.openFiles("ops:replaceFootage:" + ops.pickedMedia()[0], qsTr("Replace Footage"), false, qsTr("Media"), win.mediaPatterns) },
            { id: "clip.replaceFromSource", label: qsTr("From Source Monitor"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.length > 0 && session.sourcePath !== "",
              run: () => ops.replaceFromSource(false) },
            { id: "clip.replaceFromSourceMatch", label: qsTr("From Source Monitor, Match Frame"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.length > 0 && session.sourcePath !== "",
              run: () => ops.replaceFromSource(true) },
            { id: "clip.replaceFromBin", label: qsTr("From Bin"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.length > 0 && ops.pickedMedia().length > 0,
              run: () => ops.replaceFromBin() },
            { id: "clip.editInAudioEditor", label: qsTr("Edit in Audio Editor"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => !timeline.clipIsVideo(id) && timeline.clipKind(id) === "media"),
              run: () => {
                  const id = timeline.selection.find(i => !timeline.clipIsVideo(i) && timeline.clipKind(i) === "media")
                  if (!id) return
                  // Preferences > Audio > Render files to: beside the original, or the Captured Audio scratch disk.
                  const path = timeline.clipPath(id)
                  const folder = prefs.audioEditorRenderTo === "scratch" ? project.scratchFolder("capturedAudio") : path.substring(0, path.lastIndexOf("/"))
                  clipOps.editInAudioEditor(id, folder, prefs.audioEditorCommand)
              } },
            { id: "clip.editInCompositor", label: qsTr("Live Link"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => timeline.clipIsVideo(id) && timeline.clipKind(id) === "media"),
              run: () => {
                  const id = timeline.selection.find(i => timeline.clipIsVideo(i) && timeline.clipKind(i) === "media")
                  if (id) {
                      const base = project.path !== "" ? project.path.substring(0, project.path.lastIndexOf("/")) : prefs.cacheDirectory
                      clipOps.sendToCompositor(id, base + "/Compositor Links", prefs.compositorCommand)
                  }
              } },
            { id: "clip.renderReplace", label: qsTr("Render and Replace…"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.some(id => timeline.clipKind(id) === "media"),
              run: () => clipOps.renderAndReplace(timeline.selection, ops.renderFolder()) },
            { id: "clip.renderReplaceEffects", label: qsTr("Render and Replace with Effects…"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => { const c = timeline.clip(id); return c.kind === "media" && c.isVideo }),
              run: () => clipOps.renderAndReplace(timeline.selection, ops.renderFolder(), true) },
            { id: "clip.audioRenderReplace", label: qsTr("Render and Replace"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.some(id => !timeline.clipIsVideo(id) && timeline.clipKind(id) === "media"),
              run: () => clipOps.renderAndReplace(timeline.selection.filter(id => !timeline.clipIsVideo(id)), ops.renderFolder()) },
            { id: "clip.restoreUnrendered", label: qsTr("Restore Unrendered"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.some(id => clipOps.isRendered(id)),
              run: () => clipOps.restoreUnrendered(timeline.selection) },
            { id: "clip.extractAudio", label: qsTr("Extract Audio"), category: qsTr("Clip"), keys: [],
              enabled: () => ops.pickedMedia().some(p => mediaPool.get(p).hasAudio === true) || timeline.selection.some(id => timeline.clipKind(id) === "media"),
              run: () => {
                  const paths = Ui.activePanel !== "timeline" && ops.pickedMedia().length > 0 ? ops.pickedMedia()
                              : timeline.selection.map(id => timeline.clipPath(id)).filter((p, i, all) => p && all.indexOf(p) === i)
                  clipOps.extractAudio(paths, prefs.cacheDirectory + "/Extracted", Ui.projectBin)
              } },
            // Audacity's Effect, Analyze and Generate menus for clip audio.
            { id: "clip.processAudio", label: qsTr("Process Audio…"), category: qsTr("Clip"), keys: [], enabled: () => audioProcessDialog.audioClips().length > 0,
              run: () => audioProcessDialog.openFor("process") },
            { id: "clip.repeatAudioProcess", label: qsTr("Repeat Last Audio Process"),
              category: qsTr("Clip"), keys: [], enabled: () => !!audioProcessDialog.last && audioProcessDialog.audioClips().length > 0,
              run: () => audioProcessDialog.repeatLast() },
            { id: "clip.normalizeAudio", label: qsTr("Normalize…"), category: qsTr("Clip"), keys: [], enabled: () => audioProcessDialog.audioClips().length > 0,
              run: () => audioProcessDialog.openFor("process", "normalize") },
            { id: "clip.loudnessNormalize", label: qsTr("Loudness Normalization…"), category: qsTr("Clip"), keys: [], enabled: () => audioProcessDialog.audioClips().length > 0,
              run: () => audioProcessDialog.openFor("process", "loudness") },
            { id: "clip.reverseAudio", label: qsTr("Reverse Audio"), category: qsTr("Clip"), keys: [], enabled: () => audioProcessDialog.audioClips().length > 0,
              run: () => clipOps.processAudioLater(audioProcessDialog.audioClips(), "reverse", {}, audioProcessDialog.folder(), qsTr("Reverse Audio")) },
            { id: "clip.truncateSilence", label: qsTr("Truncate Silence…"), category: qsTr("Clip"), keys: [], enabled: () => audioProcessDialog.audioClips().length > 0,
              run: () => audioProcessDialog.openFor("process", "truncateSilence") },
            { id: "clip.clipFix", label: qsTr("Clip Fix…"), category: qsTr("Clip"), keys: [], enabled: () => audioProcessDialog.audioClips().length > 0,
              run: () => audioProcessDialog.openFor("process", "clipFix") },
            { id: "clip.applyAudioEffects", label: qsTr("Apply Audio Effects to File"), category: qsTr("Clip"), keys: [], enabled: () => audioProcessDialog.audioClips().length > 0,
              run: () => clipOps.processAudioLater(audioProcessDialog.audioClips(), "applyEffects", {}, audioProcessDialog.folder(), qsTr("Apply Audio Effects")) },
            { id: "clip.analyzeAudio", label: qsTr("Analyze Audio…"), category: qsTr("Clip"), keys: [], enabled: () => audioProcessDialog.audioClips().length > 0,
              run: () => audioProcessDialog.openFor("analyze") },
            { id: "clip.findClipping", label: qsTr("Find Clipping"), category: qsTr("Clip"), keys: [], enabled: () => audioProcessDialog.audioClips().length > 0,
              run: () => clipOps.markAudioLater(audioProcessDialog.audioClips(), "clipping", {}, qsTr("Find Clipping")) },
            { id: "clip.findClicks", label: qsTr("Find Clicks"), category: qsTr("Clip"), keys: [], enabled: () => audioProcessDialog.audioClips().length > 0,
              run: () => clipOps.markAudioLater(audioProcessDialog.audioClips(), "clicks", {}, qsTr("Find Clicks")) },
            { id: "new.generateAudio", label: qsTr("Generate Audio…"), category: qsTr("File"), keys: [], run: () => audioProcessDialog.openFor("generate") },
            { id: "clip.synchronize", label: qsTr("Synchronize…"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.length > 1,
              run: () => win.dlg(clipSyncLoader).openSync(timeline.selection) },
            { id: "clip.mergeClips", label: qsTr("Merge Clips…"), category: qsTr("Clip"), keys: [], enabled: () => ops.pickedMedia().length > 1,
              run: () => win.dlg(clipSyncLoader).openMerge(ops.pickedMedia()) },
            { id: "clip.sceneDetect", label: qsTr("Scene Edit Detection…"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.some(id => timeline.clipIsVideo(id)),
              run: () => win.dlg(sceneDetectLoader).openFor(timeline.selection) },
            { id: "clip.editSubclip", label: qsTr("Edit Subclip…"), category: qsTr("Clip"), keys: [], enabled: () => ops.pickedSubclip() !== "",
              run: () => editSubclipDialog.openFor(ops.pickedSubclip()) },
            { id: "clip.audioChannels", label: qsTr("Audio Channels…"), category: qsTr("Clip"), keys: [], enabled: () => ops.pickedMedia().length > 0,
              run: () => win.dlg(audioChannelsLoader).openFor(ops.pickedMedia()) },
            { id: "clip.modifyTimecode", label: qsTr("Timecode…"), category: qsTr("Clip"), keys: [], run: () => ops.modifyTimecode() },
            // Sequence
            { id: "sequence.analyzeLoudness", label: qsTr("Analyze Loudness"), category: qsTr("Sequence"), keys: [], enabled: () => timeline.duration > 0 && !clipOps.busy,
              run: () => clipOps.analyzeSequenceLoudness() },
            { id: "sequence.normalizeMaster", label: qsTr("Normalize Master Track…"), category: qsTr("Sequence"), keys: [], enabled: () => timeline.duration > 0 && !clipOps.busy,
              run: () => ops.normalizeMaster() },
            { id: "sequence.simplify", label: qsTr("Simplify Sequence…"), category: qsTr("Sequence"), keys: [], enabled: () => timeline.duration > 0, run: () => win.dlg(sequenceToolsLoader).openSimplify() },
            { id: "template.youtubeTutorial", label: qsTr("YouTube Tutorial"), category: qsTr("Sequence"), keys: [], run: () => win.applyFormatTemplate("youtubeTutorial", false) },
            { id: "template.short", label: qsTr("Short (9:16)"), category: qsTr("Sequence"), keys: [], run: () => win.applyFormatTemplate("short", false) },
            { id: "template.podcastClip", label: qsTr("Podcast Clip (1:1)"), category: qsTr("Sequence"), keys: [], run: () => win.applyFormatTemplate("podcastClip", false) },
            { id: "template.newYoutubeTutorial", label: qsTr("YouTube Tutorial"), category: qsTr("File"), keys: [], run: () => win.applyFormatTemplate("youtubeTutorial", true) },
            { id: "template.newShort", label: qsTr("Short (9:16)"), category: qsTr("File"), keys: [], run: () => win.applyFormatTemplate("short", true) },
            { id: "template.newPodcastClip", label: qsTr("Podcast Clip (1:1)"), category: qsTr("File"), keys: [], run: () => win.applyFormatTemplate("podcastClip", true) },
            { id: "sequence.autoReframe", label: qsTr("Smart Reframe Sequence…"), category: qsTr("Sequence"), keys: [], enabled: () => timeline.duration > 0, run: () => win.dlg(sequenceToolsLoader).openReframe() },
            { id: "sequence.sceneDetect", label: qsTr("Scene Edit Detection…"), category: qsTr("Sequence"), keys: [], enabled: () => timeline.duration > 0,
              run: () => win.dlg(sceneDetectLoader).openFor(timeline.selection) },
            // The Project panel's own keys (panel.project.*: only while it has the keyboard).
            ops.projectCommand("toggleView", qsTr("Toggle View"), ["|"]),
            ops.projectCommand("hoverScrub", qsTr("Hover Scrub"), ["Shift+H"], () => ops.projectView().hoverScrub !== false),
            ops.projectCommand("thumbControlsAll", qsTr("Thumbnail Controls for All Pointing Devices"), [], () => ops.projectView().thumbControlsAll === true),
            ops.projectCommand("thumbnailNext", qsTr("Thumbnail Size Next"), ["}"]),
            ops.projectCommand("thumbnailPrevious", qsTr("Thumbnail Size Previous"), ["{"]),
            ops.projectCommand("zoomIn", qsTr("Zoom In"), ["=", "+"]),
            ops.projectCommand("zoomOut", qsTr("Zoom Out"), ["-"]),
            Object.assign(ops.projectCommand("deleteOptions", qsTr("Delete Selection with Options…"), ["Ctrl+Del"]),
                          { enabled: () => Ui.projectSelection.length > 0, run: () => win.dlg(deleteOptionsLoader).openFor(Ui.projectSelection) }),
            ops.projectCommand("up", qsTr("Move Selection Up"), ["Up"]),
            ops.projectCommand("down", qsTr("Move Selection Down"), ["Down"]),
            ops.projectCommand("left", qsTr("Move Selection Left"), ["Left"]),
            ops.projectCommand("right", qsTr("Move Selection Right"), ["Right"]),
            ops.projectCommand("extendUp", qsTr("Extend Selection Up"), ["Shift+Up"]),
            ops.projectCommand("extendDown", qsTr("Extend Selection Down"), ["Shift+Down"]),
            ops.projectCommand("extendLeft", qsTr("Extend Selection Left"), ["Shift+Left"]),
            ops.projectCommand("extendRight", qsTr("Extend Selection Right"), ["Shift+Right"]),
            ops.projectCommand("home", qsTr("Move Selection Home"), ["Home"]),
            ops.projectCommand("end", qsTr("Move Selection End"), ["End"]),
            ops.projectCommand("pageUp", qsTr("Move Selection Page Up"), ["PgUp"]),
            ops.projectCommand("pageDown", qsTr("Move Selection Page Down"), ["PgDown"]),
            ops.projectCommand("nextField", qsTr("Next Column Field"), ["Tab"]),
            ops.projectCommand("previousField", qsTr("Previous Column Field"), ["Shift+Tab"]),
            ops.projectCommand("nextRow", qsTr("Next Row Field"), ["Return", "Enter"]),
            ops.projectCommand("previousRow", qsTr("Previous Row Field"), ["Shift+Return", "Shift+Enter"]),
            ops.projectCommand("thumbnails", qsTr("Thumbnails"), [], () => ops.projectView().thumbnails !== false),
            ops.projectCommand("previewArea", qsTr("Preview Area"), [], () => ops.projectView().previewArea === true),
            ops.projectCommand("refreshSort", qsTr("Refresh Sort"), []),
            Object.assign(ops.projectCommand("metadataDisplay", qsTr("Metadata Display…"), []), { run: () => win.dlg(metadataDisplayLoader).open() }),
            ops.projectCommand("fontSmall", qsTr("Font Size: Small"), [], () => ops.projectView().fontSize === "small"),
            ops.projectCommand("fontMedium", qsTr("Font Size: Medium"), [], () => !ops.projectView().fontSize || ops.projectView().fontSize === "medium"),
            ops.projectCommand("fontLarge", qsTr("Font Size: Large"), [], () => ops.projectView().fontSize === "large"),
            ops.projectCommand("fontExtraLarge", qsTr("Font Size: Extra Large"), [], () => ops.projectView().fontSize === "extraLarge"),
            { id: "project.setPosterFrame", label: qsTr("Set Poster Frame"), category: qsTr("Project"), keys: ["Shift+P"], run: () => projectPanel.command("setPoster") },
            { id: "project.clearPosterFrame", label: qsTr("Clear Poster Frame"), category: qsTr("Project"), keys: ["Ctrl+Shift+P"], run: () => projectPanel.command("clearPoster") },
            { id: "project.newSearchBin", label: qsTr("New Search Bin"), category: qsTr("Project"), keys: [], run: () => { Ui.showPanel("project"); projectPanel.command("newSearchBin") } },
            { id: "project.automate", label: qsTr("Automate to Sequence…"), category: qsTr("Project"), keys: [],
              enabled: () => Ui.projectSelection.some(k => !k.startsWith("bin:") && !k.startsWith("search:")),
              run: () => win.dlg(automateLoader).openFor(projectPanel.automateItems(false), projectPanel.automateItems(true)) },
            // Multi-Camera Source Sequences' thumbnails: every angle in a grid,
            // or the first camera alone.
            { id: "project.multicamThumbsGrid", label: qsTr("Multi-Camera Thumbnails: All Angles"), category: qsTr("Project"), keys: [],
              checked: () => (prefs.projectMulticamThumbs || "grid") === "grid", run: () => prefs.set("projectMulticamThumbs", "grid") },
            { id: "project.multicamThumbsCamera", label: qsTr("Multi-Camera Thumbnails: Camera 1"), category: qsTr("Project"), keys: [],
              checked: () => prefs.projectMulticamThumbs === "camera1", run: () => prefs.set("projectMulticamThumbs", "camera1") },
            { id: "project.sourceEffectThumbs", label: qsTr("Show Source Clip Effects in Thumbnails"), category: qsTr("Project"), keys: [],
              checked: () => prefs.projectSourceEffectThumbs !== false, run: () => prefs.set("projectSourceEffectThumbs", prefs.projectSourceEffectThumbs === false) },
            { id: "project.readOnly", label: qsTr("Project Read-Only"), category: qsTr("Project"), keys: [], checked: () => ops.projectView().readOnly === true,
              run: () => projectPanel.command("readOnly") },
            { id: "markers.splitVideoIn", label: qsTr("Mark Split Video In"), category: qsTr("Markers"), keys: [], run: () => ops.markSplit("videoIn") },
            { id: "markers.splitVideoOut", label: qsTr("Mark Split Video Out"), category: qsTr("Markers"), keys: [], run: () => ops.markSplit("videoOut") },
            { id: "markers.splitAudioIn", label: qsTr("Mark Split Audio In"), category: qsTr("Markers"), keys: [], run: () => ops.markSplit("audioIn") },
            { id: "markers.splitAudioOut", label: qsTr("Mark Split Audio Out"), category: qsTr("Markers"), keys: [], run: () => ops.markSplit("audioOut") },
            { id: "markers.goSplitVideoIn", label: qsTr("Go to Split Video In"), category: qsTr("Markers"), keys: [], run: () => ops.goToSplit("videoIn") },
            { id: "markers.goSplitVideoOut", label: qsTr("Go to Split Video Out"), category: qsTr("Markers"), keys: [], run: () => ops.goToSplit("videoOut") },
            { id: "markers.goSplitAudioIn", label: qsTr("Go to Split Audio In"), category: qsTr("Markers"), keys: [], run: () => ops.goToSplit("audioIn") },
            { id: "markers.goSplitAudioOut", label: qsTr("Go to Split Audio Out"), category: qsTr("Markers"), keys: [], run: () => ops.goToSplit("audioOut") },
            { id: "markers.copyPaste", label: qsTr("Copy Paste including Sequence Markers"), category: qsTr("Markers"), keys: [],
              checked: () => ops.markerOptions().copyPaste === true, run: () => ops.setMarkerOption("copyPaste", ops.markerOptions().copyPaste !== true) },
            ops.panelCommand("history", qsTr("History Panel"), "stepBackward", qsTr("Step Backward"), ["Left"]),
            ops.panelCommand("history", qsTr("History Panel"), "stepForward", qsTr("Step Forward"), ["Right"]),
            ops.panelCommand("history", qsTr("History Panel"), "delete", qsTr("Delete"), ["Backspace"]),
            ops.panelCommand("browser", qsTr("Media Browser Panel"), "directoryList", qsTr("Select Directory List"), ["Shift+Left"]),
            ops.panelCommand("browser", qsTr("Media Browser Panel"), "mediaList", qsTr("Select Media List"), ["Shift+Right"]),
            ops.panelCommand("browser", qsTr("Media Browser Panel"), "up", qsTr("Move Up"), ["Up"]),
            ops.panelCommand("browser", qsTr("Media Browser Panel"), "down", qsTr("Move Down"), ["Down"]),
            ops.panelCommand("browser", qsTr("Media Browser Panel"), "open", qsTr("Open or Import"), ["Return", "Enter"]),
            ops.panelCommand("browser", qsTr("Media Browser Panel"), "openInSource", qsTr("Open in Source Monitor"), ["Shift+O"]),
            ops.panelCommand("browser", qsTr("Media Browser Panel"), "import", qsTr("Import from Media Browser"), ["Ctrl+Alt+I"]),
            { id: "file.importFromBrowser", label: qsTr("Import from Media Browser"), category: qsTr("File"), keys: [],
              enabled: () => !!Ui.panelItems.browser && Ui.panelItems.browser.picked.length > 0, run: () => Ui.panelItems.browser.command("import") },
            ops.panelCommand("metadata", qsTr("Metadata Panel"), "play", qsTr("Play"), ["Space"]),
            ops.panelCommand("metadata", qsTr("Metadata Panel"), "loop", qsTr("Loop"), ["Ctrl+L"]),
            { id: "window.timecode", label: qsTr("Timecode"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("timecode"); Ui.focusPanelSearch("timecode") } },
            { id: "window.dashboard", label: qsTr("Dashboard"), category: qsTr("Window"), keys: [], run: () => fxDashboard.open() },
            // Alt+Shift+1..6 pick by place in the menu, like 7..9, so Edit Workspaces' order counts.
            { id: "workspace.slot1", label: qsTr("Workspace 1"), category: qsTr("Workspaces"), keys: ["Alt+Shift+1"], run: () => win.workspaceSlot(0) },
            { id: "workspace.slot2", label: qsTr("Workspace 2"), category: qsTr("Workspaces"), keys: ["Alt+Shift+2"], run: () => win.workspaceSlot(1) },
            { id: "workspace.slot3", label: qsTr("Workspace 3"), category: qsTr("Workspaces"), keys: ["Alt+Shift+3"], run: () => win.workspaceSlot(2) },
            { id: "workspace.slot4", label: qsTr("Workspace 4"), category: qsTr("Workspaces"), keys: ["Alt+Shift+4"], run: () => win.workspaceSlot(3) },
            { id: "workspace.slot5", label: qsTr("Workspace 5"), category: qsTr("Workspaces"), keys: ["Alt+Shift+5"], run: () => win.workspaceSlot(4) },
            { id: "workspace.slot6", label: qsTr("Workspace 6"), category: qsTr("Workspaces"), keys: ["Alt+Shift+6"], run: () => win.workspaceSlot(5) },
            { id: "workspace.edit", label: qsTr("Edit Workspaces…"), category: qsTr("Workspaces"), keys: [], run: () => win.dlg(editWorkspacesLoader).openNow() },
            { id: "workspace.fromProjects", label: qsTr("Import Workspace from Projects"), category: qsTr("Workspaces"), keys: [],
              checked: () => prefs.workspaceFromProjects === true, run: () => prefs.set("workspaceFromProjects", prefs.workspaceFromProjects !== true) },
            { id: "new.projectShortcut", label: qsTr("Project Shortcut…"), category: qsTr("File"), keys: [], run: () => win.openFiles("projectShortcut", qsTr("Project Shortcut"), false, qsTr("A1Edit project"), ["*.a1edit"]) },
            { id: "new.offlineFile", label: qsTr("Offline File…"), category: qsTr("File"), keys: [], run: () => offlineFileDialog.openNew() },
            { id: "file.editOffline", label: qsTr("Edit Offline…"), category: qsTr("File"), keys: [],
              enabled: () => Ui.projectSelection.length === 1 && mediaPool.offlinePaths().includes(Ui.projectSelection[0]),
              run: () => offlineFileDialog.openEdit(Ui.projectSelection[0]) },
            { id: "new.hdBars", label: qsTr("HD Bars and Tone"), category: qsTr("File"), keys: [], run: () => win.addItem("hdBars") },
            { id: "window.popProgram", label: qsTr("Pop Out Program Monitor"), category: qsTr("Window"), keys: ["Ctrl+Alt+P"],
              checked: () => Ui.programFloating, run: () => Ui.toggleProgramWindow(win.screen) },
            { id: "window.videoOutput", label: qsTr("Maximize Video Output"), category: qsTr("Window"), keys: [], checked: () => videoOutput.shown,
              run: () => videoOutput.shown = !videoOutput.shown },
            // ---- end of menus, project panel and workspaces ----
            { id: "edit.removeAttributes", label: qsTr("Remove Attributes…"), category: qsTr("Edit"), keys: [], enabled: () => timeline.selection.length > 0,
              run: () => removeAttributesDialog.openFor(timeline.selection) },
            { id: "edit.find", label: qsTr("Find…"), category: qsTr("Edit"), keys: ["Ctrl+F"], run: () => { Ui.showPanel("project"); Ui.findRequested() } },
            { id: "edit.findFaces", label: qsTr("Find Faces"), category: qsTr("Edit"), keys: [], enabled: () => !mediaPool.findingFaces && mediaPool.count > 0,
              // The Project panel's selection, or everything when nothing is picked.
              run: () => mediaPool.findFaces(Ui.projectSelection.filter(k => !k.startsWith("bin:") && !k.startsWith("search:") && !k.startsWith("shortcut:") && !k.startsWith("textstyle:"))) },
            { id: "edit.selectFindBox", label: qsTr("Select Find Box"), category: qsTr("Application"), keys: ["Shift+F"], run: () => { Ui.showPanel("project"); Ui.findRequested() } },
            { id: "edit.selectLabelGroup", label: qsTr("Select Label Group"), category: qsTr("Edit"), keys: [],
              enabled: () => timeline.selection.length > 0 || Ui.projectSelection.length > 0,
              run: () => {
                  if (Ui.activePanel === "project" && Ui.projectSelection.length > 0) {
                      const labels = Ui.projectSelection.map(k => mediaPool.labelOf(k))
                      Ui.projectSelection = mediaPool.paths().filter(p => labels.includes(mediaPool.labelOf(p)))
                  } else {
                      timeline.selectLabelGroup()
                  }
              } },
            { id: "edit.removeUnused", label: qsTr("Remove Unused"), category: qsTr("Edit"), keys: [], run: () => win.removeUnused() },
            { id: "edit.consolidateDuplicates", label: qsTr("Consolidate Duplicates"), category: qsTr("Edit"), keys: [], run: () => project.consolidateDuplicatesLater() },
            { id: "edit.editOriginal", label: qsTr("Edit Original"), category: qsTr("Edit"), keys: ["Ctrl+E"],
              enabled: () => timeline.selection.some(id => timeline.clipPath(id) !== "") || win.pickedMedia().length > 0,
              run: () => {
                  const id = timeline.selection.find(id => timeline.clipKind(id) === "media")
                  const path = Ui.activePanel === "project" && win.pickedMedia().length > 0 ? win.pickedMedia()[0] : id ? timeline.clipPath(id) : win.pickedMedia()[0]
                  // Watched: saving in the other app updates the clip and the bin.
                  if (path) clipOps.editOriginal(path, "")
              } },
            { id: "edit.keyboard", label: qsTr("Keyboard Shortcuts…"), category: qsTr("Edit"), keys: ["Ctrl+Alt+K"], run: () => win.dlg(keyboardLoader).open() },
            { id: "captions.transcribe", label: qsTr("Transcribe Sequence"), category: qsTr("Captions"), keys: [],
              run: () => { const n = transcriber.transcribeSequence(); toast.show(transcriber.engine === "" ? qsTr("Install whisper.cpp or OpenAI Whisper to transcribe (Preferences > Media Analysis & Transcription).")
                                                                         : n > 0 ? qsTr("Transcribing %n file(s)…", "", n) : qsTr("Everything in the sequence is transcribed.")) } },
            { id: "captions.fromTranscript", label: qsTr("Create Captions from Transcript…"), category: qsTr("Captions"), keys: [],
              run: () => win.dlg(createCaptionsLoader).openNew() },
            { id: "captions.alignScript", label: qsTr("Align Script…"), category: qsTr("Captions"), keys: [], run: () => win.dlg(alignScriptLoader).openNow() },
            { id: "file.projectSettings", label: qsTr("Project Settings…"), category: qsTr("File"), keys: [], run: () => win.dlg(projectSettingsLoader).open(0) },
            { id: "edit.preferences", label: qsTr("Preferences…"), category: qsTr("Edit"), keys: ["Ctrl+,"], run: () => win.dlg(preferencesLoader).open(0) },
            { id: "edit.reset", label: qsTr("Reset Options…"), category: qsTr("Edit"), keys: [], run: () => resetDialog.open() },
            // Clip
            { id: "clip.rename", label: qsTr("Rename…"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.length > 0,
              run: () => prompt.ask(qsTr("Rename Clip"), timeline.clip(timeline.selection[0]).name, (text) => timeline.setClipValue(timeline.selection, "name", text)) },
            // With the Project panel active, Audio Gain works on the picked master clips.
            { id: "clip.audioGain", label: qsTr("Audio Gain…"), category: qsTr("Clip"), keys: ["G"],
              enabled: () => timeline.selection.length > 0 || (Ui.activePanel === "project" && ops.pickedMedia().length > 0),
              run: () => Ui.activePanel === "project" && ops.pickedMedia().length > 0 ? audioGainDialog.openForMedia(ops.pickedMedia())
                                                                                     : audioGainDialog.openFor(timeline.selection) },
            // Every audio effect of the selected clips off (or back on) at once.
            { id: "clip.bypassAudioEffects", label: qsTr("Bypass Audio Effects"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.length > 0, checked: () => timeline.selection.length > 0 && !timeline.audioEffectsEnabled(timeline.selection),
              run: () => timeline.setAudioEffectsEnabled(timeline.selection, !timeline.audioEffectsEnabled(timeline.selection)) },
            // Audio effect chains between clips and mixer tracks (AudioMixer's insert menu pastes them on tracks).
            { id: "clip.autoEqSpeech", label: qsTr("Auto EQ for Speech"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => !timeline.clipIsVideo(id)),
              run: () => {
                  // Measured on a worker; the toast comes with clipOps.autoEqDone.
                  clipOps.autoEqSpeechLater(timeline.selection)
              } },
            { id: "clip.duckUnderTopClip", label: qsTr("Envelope Follower: Duck Under Top Clip"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.filter(id => !timeline.clipIsVideo(id)).length >= 2,
              run: () => timeline.followEnvelopeLater(timeline.selection, 12, false) },
            { id: "clip.followTopClip", label: qsTr("Envelope Follower: Volume Follows Top Clip"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.filter(id => !timeline.clipIsVideo(id)).length >= 2,
              run: () => timeline.followEnvelopeLater(timeline.selection, 24, true) },
            { id: "clip.trimAudioToRange", label: qsTr("Trim Audio to In/Out"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => !timeline.clipIsVideo(id)),
              run: () => clipOps.trimToRange(timeline.selection) },
            { id: "clip.duplicateToNewTrack", label: qsTr("Duplicate to New Track"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => !timeline.clipIsVideo(id)),
              run: () => clipOps.duplicateToNewTrack(timeline.selection) },
            { id: "clip.crossfadeTracks", label: qsTr("Crossfade Tracks"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.filter(id => !timeline.clipIsVideo(id)).length >= 2,
              run: () => clipOps.crossfadeTracks(timeline.selection, prefs.transitionAudioDefault || "constantPower") },
            { id: "clip.mixAndRender", label: qsTr("Mix and Render to New Track"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => !timeline.clipIsVideo(id)),
              run: () => {
                  // Mixed on a worker; the toast comes with clipOps.mixRendered.
                  if (!clipOps.mixAndRenderLater(timeline.selection, audioProcessDialog.folder()))
                      toast.show(qsTr("Nothing to mix."))
              } },
            // Audacity's Align Tracks: each track's selected audio moves as one block.
            { id: "clip.align.startToZero", label: qsTr("Align Start to Zero"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => !timeline.clipIsVideo(id)),
              run: () => clipOps.alignClips(timeline.selection, "startToZero", program.position) },
            { id: "clip.align.startToCursor", label: qsTr("Align Start to Playhead"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => !timeline.clipIsVideo(id)),
              run: () => clipOps.alignClips(timeline.selection, "startToCursor", program.position) },
            { id: "clip.align.endToCursor", label: qsTr("Align End to Playhead"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => !timeline.clipIsVideo(id)),
              run: () => clipOps.alignClips(timeline.selection, "endToCursor", program.position) },
            { id: "clip.align.together", label: qsTr("Align Together"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => !timeline.clipIsVideo(id)),
              run: () => clipOps.alignClips(timeline.selection, "together", program.position) },
            { id: "clip.align.endToEnd", label: qsTr("Align End to End"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => !timeline.clipIsVideo(id)),
              run: () => clipOps.alignClips(timeline.selection, "endToEnd", program.position) },
            { id: "clip.copyAudioEffectChain", label: qsTr("Copy Audio Effect Chain"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => timeline.clipAudioEffectsJson(id).length > 0),
              run: () => {
                  const id = timeline.selection.find(id => timeline.clipAudioEffectsJson(id).length > 0)
                  if (id !== undefined) {
                      Ui.effectChainClipboard = timeline.clipAudioEffectsJson(id)
                      toast.show(qsTr("Copied %n audio effect(s).", "", Ui.effectChainClipboard.length))
                  }
              } },
            { id: "clip.pasteAudioEffectChain", label: qsTr("Paste Audio Effect Chain"), category: qsTr("Clip"), keys: [],
              enabled: () => !!Ui.effectChainClipboard && timeline.selection.length > 0,
              run: () => timeline.applyEffects(timeline.selection, Ui.effectChainClipboard, qsTr("Paste Effect Chain")) },
            { id: "new.colorMatte", label: qsTr("Color Matte"), category: qsTr("File"), keys: [], run: () => win.addItem("matte") },
            { id: "new.blackVideo", label: qsTr("Black Video"), category: qsTr("File"), keys: [], run: () => win.addItem("black") },
            { id: "new.transparent", label: qsTr("Transparent Video"), category: qsTr("File"), keys: [], run: () => win.addItem("transparent") },
            { id: "new.bars", label: qsTr("Bars and Tone"), category: qsTr("File"), keys: [], run: () => win.addItem("bars") },
            { id: "new.leader", label: qsTr("Universal Counting Leader"), category: qsTr("File"), keys: [],
              run: () => win.addItem("leader") },
            // File > New > Photoshop File: a blank transparent PSD the
            // sequence's size, in the project, opened in the image editor;
            // saving there updates it here.
            { id: "new.photoshop", label: qsTr("Photoshop File…"), category: qsTr("File"), keys: [],
              run: () => {
                  const folder = project.path !== "" ? project.path.substring(0, project.path.lastIndexOf("/")) : prefs.cacheDirectory + "/New Files"
                  const path = clipOps.newImageFile(folder, timeline.activeName, timeline.frameWidth, timeline.frameHeight)
                  if (path === "")
                      return
                  mediaPool.addNow(path)
                  clipOps.editOriginal(path, "")
              } },
            { id: "new.adjustment", label: qsTr("Adjustment Layer"), category: qsTr("File"), keys: [], run: () => win.addItem("adjustment") },
            // With the Project panel active, on the picked master clips.
            { id: "clip.speed", label: qsTr("Speed/Duration…"), category: qsTr("Clip"), keys: ["Ctrl+R"],
              enabled: () => timeline.selection.length > 0 || (Ui.activePanel === "project" && ops.pickedMedia().length > 0),
              run: () => Ui.activePanel === "project" && ops.pickedMedia().length > 0 ? speedDialog.openForMedia(ops.pickedMedia())
                                                                                     : speedDialog.openFor(timeline.selection) },
            { id: "clip.insert", label: qsTr("Insert"), category: qsTr("Clip"), keys: [","], run: () => ops.editSource(false, Ui.sourceStreamMode) },
            { id: "clip.overwrite", label: qsTr("Overwrite"), category: qsTr("Clip"), keys: ["."], run: () => ops.editSource(true, Ui.sourceStreamMode) },
            { id: "clip.insertVideoOnly", label: qsTr("Insert Video Only"), category: qsTr("Clip"), keys: [], run: () => ops.editSource(false, 1) },
            { id: "clip.overwriteVideoOnly", label: qsTr("Overwrite Video Only"), category: qsTr("Clip"), keys: [], run: () => ops.editSource(true, 1) },
            { id: "clip.insertAudioOnly", label: qsTr("Insert Audio Only"), category: qsTr("Clip"), keys: [], run: () => ops.editSource(false, 2) },
            { id: "clip.overwriteAudioOnly", label: qsTr("Overwrite Audio Only"), category: qsTr("Clip"), keys: [], run: () => ops.editSource(true, 2) },
            { id: "clip.enable", label: qsTr("Enable"), category: qsTr("Clip"), keys: ["Shift+E"], enabled: () => timeline.selection.length > 0,
              run: () => timeline.setClipValue(timeline.selection, "enabled", !timeline.clip(timeline.selection[0]).enabled) },
            { id: "clip.group", label: qsTr("Group"), category: qsTr("Clip"), keys: ["Ctrl+G"], enabled: () => timeline.selection.length > 1, run: () => timeline.groupSelection(true) },
            { id: "clip.ungroup", label: qsTr("Ungroup"), category: qsTr("Clip"), keys: ["Ctrl+Shift+G"], enabled: () => timeline.selectionGrouped(), run: () => timeline.groupSelection(false) },
            { id: "clip.multicamEnable", label: qsTr("Enable"), category: qsTr("Multi-Camera"), keys: [],
              enabled: () => timeline.selection.some(id => timeline.isMulticamClip(id)),
              run: () => { const ids = timeline.selection.filter(id => timeline.isMulticamClip(id))
                           timeline.setMulticamEnabled(ids, !ids.every(id => timeline.multicamEnabled(id))) } },
            { id: "clip.multicamFlatten", label: qsTr("Flatten"), category: qsTr("Multi-Camera"), keys: [],
              enabled: () => timeline.selection.some(id => timeline.isMulticamClip(id)),
              run: () => timeline.flattenMulticam(timeline.selection) },
            // Timeline panel: rendering, the work area, tracks, headers and patching.
            // Render commands cover the work area while its bar shows.
            { id: "sequence.renderEffectsInOut", label: qsTr("Render Effects In to Out"), category: qsTr("Sequence"), keys: ["Return"],
              enabled: () => !previews.busy && timeline.duration > 0,
              run: () => { const r = timelinePanel.renderRange(); timelinePanel.render(r[0], r[1], 2) } },
            { id: "sequence.renderSelection", label: qsTr("Render Selection"), category: qsTr("Sequence"), keys: [],
              enabled: () => !previews.busy && timeline.selection.length > 0, run: () => timelinePanel.renderSelection() },
            { id: "sequence.joinThroughEdits", label: qsTr("Join Through Edits"), category: qsTr("Sequence"), keys: [],
              run: () => timeline.joinThroughEdits(timeline.selection) },
            { id: "sequence.addTracks", label: qsTr("Add Tracks…"), category: qsTr("Sequence"), keys: [], run: () => timelinePanel.openAddTracks() },
            { id: "sequence.deleteTracks", label: qsTr("Delete Tracks…"), category: qsTr("Sequence"), keys: [], run: () => timelinePanel.openDeleteTracks() },
            { id: "sequence.deleteEmptyTracks", label: qsTr("Delete Empty Tracks"), category: qsTr("Sequence"), keys: [], run: () => timeline.deleteEmptyTracks() },
            { id: "view.statusBar", label: qsTr("Status Bar"), category: qsTr("View"), keys: [], run: () => prefs.set("interfaceStatusBar", !prefs.interfaceStatusBar) },
            { id: "sequence.workAreaBar", label: qsTr("Work Area Bar"), category: qsTr("Sequence"), keys: [], run: () => prefs.set("timelineWorkArea", !prefs.timelineWorkArea) },
            { id: "sequence.workIn", label: qsTr("Set Work Area Bar In Point"), category: qsTr("Sequence"), keys: ["Alt+["], run: () => timelinePanel.setWorkPoint(true) },
            { id: "sequence.workOut", label: qsTr("Set Work Area Bar Out Point"), category: qsTr("Sequence"), keys: ["Alt+]"], run: () => timelinePanel.setWorkPoint(false) },
            { id: "sequence.toggleVideoTargets", label: qsTr("Toggle All Video Tracks Targeting"), category: qsTr("Sequence"), keys: ["Ctrl+0"],
              run: () => timeline.setTargeted(true, !timeline.videoTargeted) },
            { id: "sequence.toggleAudioTargets", label: qsTr("Toggle All Audio Tracks Targeting"), category: qsTr("Sequence"), keys: ["Ctrl+9"],
              run: () => timeline.setTargeted(false, !timeline.audioTargeted) },
            // Premiere 25.5: mute, solo and track output shortcuts acting on
            // the targeted tracks (assign keys in Keyboard Shortcuts).
            { id: "sequence.toggleTargetedMute", label: qsTr("Toggle Mute for All Targeted Audio Tracks"), category: qsTr("Sequence"), keys: [],
              enabled: () => timeline.targetedTracks.length > 0, run: () => timeline.toggleTargetedFlag(false, "muted") },
            { id: "sequence.toggleTargetedSolo", label: qsTr("Toggle Solo for All Targeted Audio Tracks"), category: qsTr("Sequence"), keys: [],
              enabled: () => timeline.targetedTracks.length > 0, run: () => timeline.toggleTargetedFlag(false, "solo") },
            { id: "sequence.toggleTargetedOutput", label: qsTr("Toggle Track Output for All Targeted Video Tracks"), category: qsTr("Sequence"), keys: [],
              enabled: () => timeline.targetedTracks.length > 0, run: () => timeline.toggleTargetedFlag(true, "hidden") },
            { id: "sequence.toggleVideoPatch", label: qsTr("Toggle All Source Video"), category: qsTr("Sequence"), keys: ["Ctrl+Alt+0"], run: () => timeline.videoPatched = !timeline.videoPatched },
            { id: "sequence.toggleAudioPatch", label: qsTr("Toggle All Source Audio"), category: qsTr("Sequence"), keys: ["Ctrl+Alt+9"], run: () => timeline.audioPatched = !timeline.audioPatched },
            // Premiere 26's transition (fade) handles: shortcuts can be set in Keyboard Shortcuts.
            { id: "timeline.toggleVideoFadeHandles", label: qsTr("Show Video Transition Handles"), category: qsTr("Timeline"), keys: [], run: () => prefs.set("timelineVideoFades", !prefs.timelineVideoFades) },
            { id: "timeline.toggleAudioFadeHandles", label: qsTr("Show Audio Transition Handles"), category: qsTr("Timeline"), keys: [], run: () => prefs.set("timelineAudioFades", !prefs.timelineAudioFades) },
            { id: "timeline.customizeVideoHeader", label: qsTr("Customize Video Header…"), category: qsTr("Timeline"), keys: [], run: () => timelinePanel.customizeHeader(true) },
            { id: "timeline.customizeAudioHeader", label: qsTr("Customize Audio Header…"), category: qsTr("Timeline"), keys: [], run: () => timelinePanel.customizeHeader(false) },
            { id: "markers.ripple", label: qsTr("Ripple Sequence Markers"), category: qsTr("Markers"), keys: [], run: () => prefs.set("markersRipple", !prefs.markersRipple) },
            { id: "sequence.renderInOut", label: qsTr("Render In to Out"), category: qsTr("Sequence"), keys: [],
              enabled: () => !previews.busy && timeline.duration > 0,
              run: () => { const r = timelinePanel.renderRange(); timelinePanel.render(r[0], r[1], 1) } },
            { id: "sequence.renderAudio", label: qsTr("Render Audio"), category: qsTr("Sequence"), keys: [],
              enabled: () => !previews.busy && timeline.duration > 0,
              run: () => { const r = timelinePanel.renderRange(); previews.renderAudio(r[0], r[1]) } },
            { id: "sequence.cancelRender", label: qsTr("Stop Rendering"), category: qsTr("Sequence"), keys: [], enabled: () => previews.busy, run: () => previews.cancel() },
            { id: "sequence.deleteRenderInOut", label: qsTr("Delete Render Files In to Out"), category: qsTr("Sequence"), keys: [],
              run: () => { const r = timelinePanel.renderRange(); previews.deleteRange(r[0], r[1]) } },
            { id: "sequence.deleteRenderFiles", label: qsTr("Delete Render Files"), category: qsTr("Sequence"), keys: [], run: () => previews.deleteAll() },
            { id: "sequence.expandTracks", label: qsTr("Expand All Tracks"), category: qsTr("Sequence"), keys: ["Shift+="], run: () => timeline.setTrackHeights(2, Math.round(prefs.timelineTrackHeight * 2.4)) },
            { id: "sequence.minimizeTracks", label: qsTr("Minimize All Tracks"), category: qsTr("Sequence"), keys: ["Shift+-"], run: () => timeline.setTrackHeights(2, 0) },
            { id: "sequence.addSubmix", label: qsTr("Add Submix Track"), category: qsTr("Sequence"), keys: [], run: () => { timeline.addSubmix(); Ui.showPanel("mixer") } },
            { id: "sequence.trimMode", label: qsTr("Trim Mode"), category: qsTr("Sequence"), keys: ["Shift+T"],
              run: () => { Ui.trimMode = !Ui.trimMode; if (Ui.trimMode) { Ui.showPanel("program"); const p = timeline.editPointAt(program.position); if (p.frame !== undefined) program.seek(p.frame) } } },
            { id: "trim.backward", label: qsTr("Trim Backward"), category: qsTr("Sequence"), keys: ["Ctrl+Left"],
              run: () => { if (!win.nudgeObject(-1, 0) && !Ui.trimNudge(-1) && Qt.platform.os === "osx") Ui.player().seek(0) } },
            { id: "trim.forward", label: qsTr("Trim Forward"), category: qsTr("Sequence"), keys: ["Ctrl+Right"],
              run: () => { if (!win.nudgeObject(1, 0) && !Ui.trimNudge(1) && Qt.platform.os === "osx") Ui.player().seek(Ui.player().duration) } },
            { id: "trim.backwardMany", label: qsTr("Trim Backward Many"), category: qsTr("Sequence"), keys: ["Ctrl+Shift+Left"], run: () => win.nudgeObject(-5, 0) || Ui.trimNudge(-Ui.largeTrimFrames()) },
            { id: "trim.forwardMany", label: qsTr("Trim Forward Many"), category: qsTr("Sequence"), keys: ["Ctrl+Shift+Right"], run: () => win.nudgeObject(5, 0) || Ui.trimNudge(Ui.largeTrimFrames()) },
            // Premiere's Select Nearest Edit Point as ...: the edit nearest
            // the playhead on the targeted tracks, picked as that kind of trim.
            { id: "sequence.selectEditRippleIn", label: qsTr("Select Nearest Edit Point as Ripple In"), category: qsTr("Sequence"), keys: [], run: () => win.pickNearestEdit(true, "ripple") },
            { id: "sequence.selectEditRippleOut", label: qsTr("Select Nearest Edit Point as Ripple Out"), category: qsTr("Sequence"), keys: [], run: () => win.pickNearestEdit(false, "ripple") },
            { id: "sequence.selectEditRoll", label: qsTr("Select Nearest Edit Point as Roll"), category: qsTr("Sequence"), keys: [], run: () => win.pickNearestEdit(true, "roll") },
            { id: "sequence.selectEditTrimIn", label: qsTr("Select Nearest Edit Point as Trim In"), category: qsTr("Sequence"), keys: [], run: () => win.pickNearestEdit(true, "trim") },
            { id: "sequence.selectEditTrimOut", label: qsTr("Select Nearest Edit Point as Trim Out"), category: qsTr("Sequence"), keys: [], run: () => win.pickNearestEdit(false, "trim") },
            { id: "sequence.toggleTrimType", label: qsTr("Toggle Trim Type"), category: qsTr("Sequence"), keys: [], enabled: () => Ui.selectedEdits.length > 0,
              run: () => { const next = { trim: "ripple", ripple: "roll", roll: "trim" }; Ui.selectedEdits = Ui.selectedEdits.map(e => Object.assign({}, e, { mode: next[e.mode] || "trim" })) } },
            { id: "sequence.closeGap", label: qsTr("Close All Gaps"), category: qsTr("Sequence"), keys: ["Ctrl+Alt+G"], run: () => timeline.closeGaps() },
            { id: "sequence.closeTrackGaps", label: qsTr("Close Gaps on Targeted Track"), category: qsTr("Sequence"), keys: [],
              run: () => { const t = timeline.videoTarget >= 0 ? timeline.videoTarget : timeline.audioTarget; if (t >= 0) timeline.closeGapsOnTrack(t) } },
            { id: "timeline.revealPlayhead", label: qsTr("Reveal Playhead in Timeline"), category: qsTr("Timeline"), keys: ["Shift+\\"],
              run: () => timelinePanel.revealPlayhead() },
            { id: "sequence.nextGap", label: qsTr("Go to Next Gap"), category: qsTr("Sequence"), keys: ["Shift+;"], run: () => program.seek(timeline.nextGap(program.position)) },
            { id: "sequence.previousGap", label: qsTr("Go to Previous Gap"), category: qsTr("Sequence"), keys: ["Ctrl+Shift+;"], run: () => program.seek(timeline.previousGap(program.position)) },
            { id: "clip.link", label: qsTr("Link"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.length > 1, run: () => timeline.setLinked(true) },
            { id: "clip.unlink", label: qsTr("Unlink"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.length > 0, run: () => timeline.setLinked(false) },
            // Ctrl+L, as Premiere's Link/Unlink: unlinks a linked selection,
            // links anything else.
            { id: "clip.toggleLink", label: qsTr("Link / Unlink"), category: qsTr("Clip"), keys: ["Ctrl+L"], enabled: () => timeline.selection.length > 0,
              run: () => {
                  const linked = timeline.selection.some(id => timeline.clip(id).link > 0)
                  if (linked)
                      timeline.setLinked(false)
                  else if (timeline.selection.length > 1)
                      timeline.setLinked(true)
              } },
            { id: "clip.centerInFrame", label: qsTr("Center in Frame"), category: qsTr("Clip"), keys: ["Ctrl+Shift+C"],
              enabled: () => timeline.selection.some(id => timeline.clipIsVideo(id)), run: () => win.centerInFrame() },
            { id: "clip.nest", label: qsTr("Nest…"), category: qsTr("Clip"), keys: ["Alt+N"], enabled: () => timeline.selection.length > 0, run: () => timeline.nestSelection() },
            { id: "clip.removeTransitions", label: qsTr("Remove Transitions"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.length > 0, run: () => timeline.removeTransitions() },
            { id: "clip.openInSource", label: qsTr("Open in Source Monitor"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.length > 0,
              run: () => win.openClipInSource(timeline.selection[0]) },
            { id: "clip.revealInProject", label: qsTr("Reveal in Project"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.length > 0,
              run: () => win.revealSource(timeline.clip(timeline.selection[0]).path) },
            { id: "clip.proxy", label: qsTr("Create Proxies"), category: qsTr("Clip"), keys: [], run: () => proxies.create(timeline.selection.map(id => timeline.clipPath(id))) },
            // Sequence
            { id: "sequence.settings", label: qsTr("Sequence Settings…"), category: qsTr("Sequence"), keys: [], run: () => win.dlg(sequenceLoader).openSettings() },
            { id: "sequence.rename", label: qsTr("Rename Sequence…"), category: qsTr("Sequence"), keys: [],
              run: () => prompt.ask(qsTr("Rename Sequence"), timeline.activeName, (text) => timeline.renameSequence(timeline.activeSequence, text)) },
            { id: "sequence.duplicate", label: qsTr("Duplicate Sequence"), category: qsTr("Sequence"), keys: [], run: () => timeline.duplicateSequence(timeline.activeSequence) },
            { id: "sequence.matchFrame", label: qsTr("Match Frame"), category: qsTr("Sequence"), keys: ["F"],
              run: () => {
                  const id = timeline.clipAt(timeline.videoTarget, program.position)
                  if (!id) return
                  const clip = timeline.clip(id)
                  session.loadSource(clip.path)
                  source.seek(clip.inPoint + (program.position - clip.start) * clip.speed)
                  if (prefs.timelineMatchFrameIn) session.markSourceIn() // Timeline preference
                  Ui.activeMonitor = "source"
                  Ui.showSourceTab()
              } },
            { id: "sequence.addEdit", label: qsTr("Add Edit"), category: qsTr("Sequence"), keys: ["Ctrl+K"], run: () => timeline.splitAt(program.position) },
            { id: "sequence.addEditAll", label: qsTr("Add Edit to All Tracks"), category: qsTr("Sequence"), keys: ["Ctrl+Shift+K"], run: () => { timeline.clearSelection(); timeline.splitAt(program.position, true) } },
            { id: "sequence.extendEdit", label: qsTr("Extend Selected Edit to Playhead"), category: qsTr("Sequence"), keys: ["E"], enabled: () => timeline.selection.length > 0,
              run: () => {
                  const clip = timeline.clip(timeline.selection[0])
                  const head = Math.abs(program.position - clip.start) < Math.abs(program.position - (clip.start + clip.length))
                  timeline.trimSelection(clip.clipId, head, head ? program.position - clip.start : program.position - clip.start - clip.length)
              } },
            // On the selected clips' cuts (every one of them, as Premiere), or
            // with none selected the cut at the playhead on the targeted
            // tracks. They used to ignore the selection and put one
            // transition at the playhead's cut.
            { id: "sequence.videoTransition", label: qsTr("Apply Video Transition"), category: qsTr("Sequence"), keys: ["Ctrl+D"], run: () => timeline.addTransition(program.position, true, false, prefs.transitionVideoDefault, Ui.transitionFrames(true), true) },
            { id: "sequence.audioTransition", label: qsTr("Apply Audio Transition"), category: qsTr("Sequence"), keys: ["Ctrl+Shift+D"], run: () => timeline.addTransition(program.position, false, true, prefs.transitionAudioDefault, Ui.transitionFrames(false), true) },
            { id: "sequence.defaultTransitions", label: qsTr("Apply Default Transitions to Selection"), category: qsTr("Sequence"), keys: ["Shift+D"], run: () => timeline.addTransition(program.position, true, true, "", Ui.transitionFrames(true)) },
            { id: "sequence.lift", label: qsTr("Lift"), category: qsTr("Sequence"), keys: [";"], run: () => timeline.liftInOut(false) },
            { id: "sequence.extract", label: qsTr("Extract"), category: qsTr("Sequence"), keys: ["'"], run: () => timeline.liftInOut(true) },
            { id: "sequence.zoomIn", label: qsTr("Zoom In"), category: qsTr("Sequence"), keys: ["=", "+"], run: () => timelinePanel.zoomBy(1.5) },
            { id: "sequence.labelsTrack", label: qsTr("Show Labels Track"), category: qsTr("Sequence"), keys: [], run: () => prefs.set("timelineLabelsTrack", !prefs.timelineLabelsTrack) },
            { id: "markers.importLabels", label: qsTr("Import Labels…"), category: qsTr("Markers"), keys: [],
              run: () => win.chooseFile(false, qsTr("Import Labels"), "", qsTr("Audacity labels"), ["*.txt"], (file) => {
                  const n = timeline.importLabels(file)
                  toast.show(n > 0 ? qsTr("%n label(s) imported as markers.", "", n) : qsTr("No labels in %1.").arg(file.split("/").pop()))
                  if (n > 0) prefs.set("timelineLabelsTrack", true)
              }) },
            { id: "markers.exportLabels", label: qsTr("Export Labels…"), category: qsTr("Markers"), keys: [], enabled: () => timeline.markers.length > 0,
              run: () => win.chooseFile(true, qsTr("Export Labels"), timeline.activeName + " labels.txt", qsTr("Audacity labels"), ["*.txt"],
                                        (file) => toast.show(timeline.exportLabels(file) ? qsTr("Saved %1").arg(file.split("/").pop()) : qsTr("Couldn't save the labels."))) },
            { id: "sequence.sampleView", label: qsTr("Sample View"), category: qsTr("Sequence"), keys: [], run: () => timelinePanel.sampleView.toggle() },
            { id: "sequence.zoomOut", label: qsTr("Zoom Out"), category: qsTr("Sequence"), keys: ["-"], run: () => timelinePanel.zoomBy(1 / 1.5) },
            { id: "sequence.zoomFit", label: qsTr("Zoom to Sequence"), category: qsTr("Sequence"), keys: ["\\"], run: () => timelinePanel.zoomToFit() },
            { id: "sequence.snap", label: qsTr("Snap in Timeline"), category: qsTr("Sequence"), keys: ["S"], run: () => Ui.snapping = !Ui.snapping },
            { id: "sequence.linkedSelection", label: qsTr("Linked Selection"), category: qsTr("Sequence"), keys: [], run: () => timeline.linkedSelection = !timeline.linkedSelection },
            { id: "sequence.addVideoTrack", label: qsTr("Add Video Track"), category: qsTr("Sequence"), keys: [], run: () => timeline.addTrack(true) },
            { id: "sequence.addAudioTrack", label: qsTr("Add Audio Track"), category: qsTr("Sequence"), keys: [], run: () => timeline.addTrack(false) },
            { id: "sequence.nudgeUp", label: qsTr("Nudge Clip Selection Up"), category: qsTr("Sequence"), keys: ["Alt+Up"],
              enabled: () => timeline.selection.length > 0, run: () => win.nudgeTrack(-1) },
            { id: "sequence.nudgeDown", label: qsTr("Nudge Clip Selection Down"), category: qsTr("Sequence"), keys: ["Alt+Down"],
              enabled: () => timeline.selection.length > 0, run: () => win.nudgeTrack(1) },
            { id: "sequence.nudgeLeft", label: qsTr("Nudge Clip Selection Left One Frame"), category: qsTr("Sequence"), keys: ["Alt+Left"], run: () => timeline.nudgeSelection(-1) },
            { id: "sequence.nudgeRight", label: qsTr("Nudge Clip Selection Right One Frame"), category: qsTr("Sequence"), keys: ["Alt+Right"], run: () => timeline.nudgeSelection(1) },
            { id: "sequence.nudgeLeftMany", label: qsTr("Nudge Clip Selection Left Five Frames"), category: qsTr("Sequence"), keys: ["Alt+Shift+Left"], run: () => timeline.nudgeSelection(-prefs.trimLargeOffset) },
            { id: "sequence.nudgeRightMany", label: qsTr("Nudge Clip Selection Right Five Frames"), category: qsTr("Sequence"), keys: ["Alt+Shift+Right"], run: () => timeline.nudgeSelection(prefs.trimLargeOffset) },
            { id: "sequence.rippleTrimPrevious", label: qsTr("Ripple Trim Previous Edit to Playhead"), category: qsTr("Sequence"), keys: ["Q"], run: () => win.rippleTrimToPlayhead(true) },
            { id: "sequence.rippleTrimNext", label: qsTr("Ripple Trim Next Edit to Playhead"), category: qsTr("Sequence"), keys: ["W"], run: () => win.rippleTrimToPlayhead(false) },
            { id: "sequence.trimPrevious", label: qsTr("Trim Previous Edit to Playhead"), category: qsTr("Sequence"), keys: ["Ctrl+Alt+Q"], run: () => win.rippleTrimToPlayhead(true, false) },
            { id: "sequence.trimNext", label: qsTr("Trim Next Edit to Playhead"), category: qsTr("Sequence"), keys: ["Ctrl+Alt+W"], run: () => win.rippleTrimToPlayhead(false, false) },
            { id: "sequence.slideLeft", label: qsTr("Slide Clip Selection Left One Frame"), category: qsTr("Sequence"), keys: ["Alt+,"], run: () => win.slideSelection(-1) },
            { id: "sequence.slideRight", label: qsTr("Slide Clip Selection Right One Frame"), category: qsTr("Sequence"), keys: ["Alt+."], run: () => win.slideSelection(1) },
            { id: "sequence.slideLeftMany", label: qsTr("Slide Clip Selection Left Five Frames"), category: qsTr("Sequence"), keys: ["Alt+Shift+,"], run: () => win.slideSelection(-prefs.trimLargeOffset) },
            { id: "sequence.slideRightMany", label: qsTr("Slide Clip Selection Right Five Frames"), category: qsTr("Sequence"), keys: ["Alt+Shift+."], run: () => win.slideSelection(prefs.trimLargeOffset) },
            { id: "sequence.slipLeft", label: qsTr("Slip Clip Selection Left One Frame"), category: qsTr("Sequence"), keys: ["Ctrl+Alt+Left"], enabled: () => timeline.selection.length > 0, run: () => timeline.slipClips(timeline.selection, 1) },
            { id: "sequence.slipRight", label: qsTr("Slip Clip Selection Right One Frame"), category: qsTr("Sequence"), keys: ["Ctrl+Alt+Right"], enabled: () => timeline.selection.length > 0, run: () => timeline.slipClips(timeline.selection, -1) },
            { id: "sequence.slipLeftMany", label: qsTr("Slip Clip Selection Left Five Frames"), category: qsTr("Sequence"), keys: ["Ctrl+Alt+Shift+Left"], enabled: () => timeline.selection.length > 0, run: () => timeline.slipClips(timeline.selection, prefs.trimLargeOffset) },
            { id: "sequence.slipRightMany", label: qsTr("Slip Clip Selection Right Five Frames"), category: qsTr("Sequence"), keys: ["Ctrl+Alt+Shift+Right"], enabled: () => timeline.selection.length > 0, run: () => timeline.slipClips(timeline.selection, -prefs.trimLargeOffset) },
            { id: "sequence.videoTracksTaller", label: qsTr("Increase Video Tracks Height"), category: qsTr("Sequence"), keys: ["Ctrl+="], run: () => win.scaleTrackHeights(true, 1.25) },
            { id: "sequence.videoTracksShorter", label: qsTr("Decrease Video Tracks Height"), category: qsTr("Sequence"), keys: ["Ctrl+-"], run: () => win.scaleTrackHeights(true, 0.8) },
            { id: "sequence.audioTracksTaller", label: qsTr("Increase Audio Tracks Height"), category: qsTr("Sequence"), keys: ["Alt+="], run: () => win.scaleTrackHeights(false, 1.25) },
            { id: "sequence.audioTracksShorter", label: qsTr("Decrease Audio Tracks Height"), category: qsTr("Sequence"), keys: ["Alt+-"], run: () => win.scaleTrackHeights(false, 0.8) },
            { id: "sequence.nextScreen", label: qsTr("Show Next Screen"), category: qsTr("Sequence"), keys: ["PgDown"], run: () => timelinePanel.pageBy(1) },
            { id: "sequence.previousScreen", label: qsTr("Show Previous Screen"), category: qsTr("Sequence"), keys: ["PgUp"], run: () => timelinePanel.pageBy(-1) },
            { id: "sequence.selectAtPlayhead", label: qsTr("Select Clip at Playhead"), category: qsTr("Sequence"), keys: ["D"], run: () => timeline.selectAtPlayhead(program.position) },
            { id: "sequence.selectNextClip", label: qsTr("Select Next Clip"), category: qsTr("Sequence"), keys: ["Ctrl+Down"], run: () => win.nudgeObject(0, 1) || win.selectAdjacentClip(true) },
            { id: "sequence.selectPreviousClip", label: qsTr("Select Previous Clip"), category: qsTr("Sequence"), keys: ["Ctrl+Up"], run: () => win.nudgeObject(0, -1) || win.selectAdjacentClip(false) },
            // Program Monitor: with it (or Graphics Studio) in focus, Ctrl+arrows
            // nudge the selected graphic layer or clip by a pixel, Shift by five.
            { id: "monitor.nudgeUp", label: qsTr("Nudge Selected Object Up"), category: qsTr("Program Monitor"), keys: [], run: () => win.nudgeObject(0, -1, true) },
            { id: "monitor.nudgeDown", label: qsTr("Nudge Selected Object Down"), category: qsTr("Program Monitor"), keys: [], run: () => win.nudgeObject(0, 1, true) },
            { id: "monitor.nudgeLeft", label: qsTr("Nudge Selected Object Left"), category: qsTr("Program Monitor"), keys: [], run: () => win.nudgeObject(-1, 0, true) },
            { id: "monitor.nudgeRight", label: qsTr("Nudge Selected Object Right"), category: qsTr("Program Monitor"), keys: [], run: () => win.nudgeObject(1, 0, true) },
            { id: "monitor.nudgeUpFive", label: qsTr("Nudge Selected Object Up by Five"), category: qsTr("Program Monitor"), keys: ["Ctrl+Shift+Up"], run: () => win.nudgeObject(0, -5) },
            { id: "monitor.nudgeDownFive", label: qsTr("Nudge Selected Object Down by Five"), category: qsTr("Program Monitor"), keys: ["Ctrl+Shift+Down"], run: () => win.nudgeObject(0, 5) },
            { id: "sequence.nextGapTrack", label: qsTr("Go to Next Gap in Track"), category: qsTr("Sequence"), keys: [],
              run: () => program.seek(timeline.gapOnTrack(timeline.videoTarget, program.position, true)) },
            { id: "sequence.previousGapTrack", label: qsTr("Go to Previous Gap in Track"), category: qsTr("Sequence"), keys: [],
              run: () => program.seek(timeline.gapOnTrack(timeline.videoTarget, program.position, false)) },
            { id: "sequence.selectionFollowsPlayhead", label: qsTr("Selection Follows Playhead"), category: qsTr("Sequence"), keys: [],
              run: () => { Ui.selectionFollowsPlayhead = !Ui.selectionFollowsPlayhead; if (Ui.selectionFollowsPlayhead) win.followSelection() } },
            { id: "sequence.makeSubsequence", label: qsTr("Make Subsequence"), category: qsTr("Sequence"), keys: ["Shift+U"], enabled: () => timeline.selection.length > 0, run: () => timeline.makeSubsequence() },
            { id: "sequence.reverseMatchFrame", label: qsTr("Reverse Match Frame"), category: qsTr("Sequence"), keys: ["Shift+R"], enabled: () => session.sourcePath !== "",
              run: () => {
                  const frame = timeline.reverseMatchFrame(session.sourcePath, source.position)
                  if (frame < 0) { toast.show(qsTr("The Source Monitor's frame isn't in this sequence.")); return }
                  program.pause(); program.seek(frame); Ui.activeMonitor = "program"; Ui.showPanel("program")
              } },
            { id: "sequence.revealNested", label: qsTr("Reveal Nested Sequence"), category: qsTr("Sequence"), keys: ["Ctrl+Shift+F"],
              enabled: () => timeline.selection.some(id => timeline.clipKind(id) === "sequence"),
              run: () => win.openNested(timeline.selection.find(id => timeline.clipKind(id) === "sequence")) },
            { id: "sequence.navigateNested", label: qsTr("Step Into Nested / Next Sequence"), category: qsTr("Sequence"), keys: ["Shift+Return", "Shift+Enter"],
              run: () => win.navigateNestOrSequence() },
            { id: "sequence.nextCaption", label: qsTr("Go to Next Caption Segment"), category: qsTr("Captions"), keys: ["Ctrl+Alt+Down"], enabled: () => timeline.captions.length > 0,
              run: () => { const c = timeline.captions.find(c => c.start > program.position); if (c) { program.seek(c.start); Ui.selectedCaption = c.id } } },
            { id: "sequence.previousCaption", label: qsTr("Go to Previous Caption Segment"), category: qsTr("Captions"), keys: ["Ctrl+Alt+Up"], enabled: () => timeline.captions.length > 0,
              run: () => { const list = timeline.captions.filter(c => c.start < program.position); if (list.length) { const c = list[list.length - 1]; program.seek(c.start); Ui.selectedCaption = c.id } } },
            { id: "clip.volumeUp", label: qsTr("Increase Clip Volume"), category: qsTr("Clip"), keys: ["]"], run: () => win.nudgeClipVolume(1) },
            { id: "clip.volumeDown", label: qsTr("Decrease Clip Volume"), category: qsTr("Clip"), keys: ["["], run: () => win.nudgeClipVolume(-1) },
            { id: "clip.volumeUpMany", label: qsTr("Increase Clip Volume Many"), category: qsTr("Clip"), keys: ["Shift+]", "}"], run: () => win.nudgeClipVolume(prefs.audioLargeVolumeStep) },
            { id: "clip.volumeDownMany", label: qsTr("Decrease Clip Volume Many"), category: qsTr("Clip"), keys: ["Shift+[", "{"], run: () => win.nudgeClipVolume(-prefs.audioLargeVolumeStep) },
            { id: "markers.selection", label: qsTr("Mark Selection"), category: qsTr("Markers"), keys: ["/"], enabled: () => timeline.selection.length > 0,
              run: () => {
                  const clips = timeline.selection.map(id => timeline.clip(id))
                  const from = Math.min(...clips.map(c => c.start)), to = Math.max(...clips.map(c => c.start + c.length))
                  timeline.setInPoint(from); timeline.setOutPoint(to)
              } },
            // Markers
            { id: "markers.in", label: qsTr("Mark In"), category: qsTr("Markers"), keys: ["I"], run: () => win.markIn() },
            { id: "markers.out", label: qsTr("Mark Out"), category: qsTr("Markers"), keys: ["O"], run: () => win.markOut() },
            { id: "markers.clip", label: qsTr("Mark Clip"), category: qsTr("Markers"), keys: ["X"], run: () => timeline.markClip(program.position) },
            { id: "markers.goIn", label: qsTr("Go to In"), category: qsTr("Markers"), keys: ["Shift+I"], run: () => { const f = win.markOf("in"); if (f >= 0) Ui.player().seek(f) } },
            { id: "markers.goOut", label: qsTr("Go to Out"), category: qsTr("Markers"), keys: ["Shift+O"], run: () => { const f = win.markOf("out"); if (f >= 0) Ui.player().seek(Math.max(0, f - 1)) } },
            { id: "markers.clearIn", label: qsTr("Clear In"), category: qsTr("Markers"), keys: ["Ctrl+Shift+I"], run: () => Ui.activeMonitor === "source" ? session.clearSourceMarks() : timeline.setInPoint(-1) },
            { id: "markers.clearOut", label: qsTr("Clear Out"), category: qsTr("Markers"), keys: ["Ctrl+Shift+O"], run: () => Ui.activeMonitor === "source" ? session.clearSourceMarks() : timeline.setOutPoint(-1) },
            { id: "markers.clearInOut", label: qsTr("Clear In and Out"), category: qsTr("Markers"), keys: ["Ctrl+Shift+X"], run: () => Ui.activeMonitor === "source" ? session.clearSourceMarks() : timeline.clearInOut() },
            // Typed offsets, as Premiere: keypad + or - with clips (or edit
            // points) picked opens an offset to type; Enter moves (or trims) them.
            { id: "timeline.offsetForward", label: qsTr("Move or Trim Selection by Typed Offset (+)"), category: qsTr("Timeline"), keys: ["Num++"],
              enabled: () => Ui.activePanel === "timeline" && (timeline.selection.length > 0 || Ui.selectedEdits.length > 0),
              run: () => timelinePanel.startOffset("+") },
            { id: "timeline.offsetBack", label: qsTr("Move or Trim Selection by Typed Offset (-)"), category: qsTr("Timeline"), keys: ["Num+-"],
              enabled: () => Ui.activePanel === "timeline" && (timeline.selection.length > 0 || Ui.selectedEdits.length > 0),
              run: () => timelinePanel.startOffset("-") },
            { id: "markers.add", label: qsTr("Add Marker"), category: qsTr("Markers"), keys: ["M"], run: () => {
                // In the Source Monitor with loaded media, add a source marker.
                if (Ui.activePanel === "source" && session.sourcePath !== "") {
                    if (!session.addSourceMarker() && mediaPool.markersReadOnly)
                        Ui.toast(qsTr("The project is read-only, so its clips' markers can't change."))
                    return
                }
                // A clip picked in the Timeline under the playhead takes the
                // marker itself (a clip marker), as Premiere does; a linked
                // pair gets one each.
                if (Ui.activePanel === "timeline" && timeline.selection.length > 0) {
                    const under = timeline.selection.filter(id => { const c = timeline.clip(id); return c && program.position >= c.start && program.position < c.start + c.length })
                    if (under.length > 0) {
                        let added = 0
                        timeline.beginGesture()
                        for (const id of under)
                            if (timeline.addClipMarker(id, program.position))
                                added++
                        timeline.endGesture()
                        if (added === 0)
                            toast.show(qsTr("Clip marker already at %1").arg(timeline.timecode(program.position)))
                        return
                    }
                }
                // M on an existing marker opens it when paused, as pressing M
                // twice does in Premiere; while playing, toast instead of
                // popping a modal dialog mid-playback.
                if (timeline.markerIndexAt(program.position) >= 0) {
                    if (program.playing)
                        toast.show(qsTr("Marker already at %1").arg(timeline.timecode(program.position)))
                    else
                        Ui.editMarker(program.position)
                } else {
                    timeline.addMarker(program.position)
                }
            } },
            { id: "markers.edit", label: qsTr("Edit Marker…"), category: qsTr("Markers"), keys: [], enabled: () => timeline.markerIndexAt(program.position) >= 0, run: () => Ui.editMarker(program.position) },
            // The markers picked on the ruler (one undo step), else the one at the playhead.
            { id: "markers.clear", label: qsTr("Clear Selected Marker"), category: qsTr("Markers"), keys: ["Ctrl+Alt+M"],
              enabled: () => Ui.pickedMarkers.length > 0 || timeline.markerIndexAt(program.position) >= 0,
              run: () => {
                  const picked = Ui.pickedMarkers.filter(f => timeline.markerIndexAt(f) >= 0)
                  Ui.pickedMarkers = []
                  if (picked.length === 0) {
                      timeline.removeMarker(program.position)
                      return
                  }
                  timeline.beginGesture()
                  for (const f of picked)
                      timeline.removeMarker(f)
                  timeline.endGesture()
              } },
            { id: "markers.clearAll", label: qsTr("Clear All Markers"), category: qsTr("Markers"), keys: ["Ctrl+Alt+Shift+M"], enabled: () => timeline.markers.length > 0, run: () => timeline.clearMarkers() },
            { id: "lumetri.saveCube", label: qsTr("Save .cube…"), category: qsTr("Color"), keys: [], enabled: () => lumetriPanel.targetId !== 0,
              run: () => win.saveFile("lumetriCube", qsTr("Save .cube"), (lumetriPanel.target.name || "Color Studio").replace(/\.[^.]*$/, "") + ".cube", qsTr("Cube LUTs"), ["*.cube"]) },
            { id: "lumetri.saveLook", label: qsTr("Save .look…"), category: qsTr("Color"), keys: [], enabled: () => lumetriPanel.targetId !== 0,
              run: () => win.saveFile("lumetriLook", qsTr("Save .look"), (lumetriPanel.target.name || "Color Studio").replace(/\.[^.]*$/, "") + ".look", qsTr("SpeedGrade Looks"), ["*.look"]) },
            // Graphics and Titles, Effect Controls and caption tracks.
            { id: "graphics.newVerticalText", label: qsTr("New Layer > Vertical Text"), category: qsTr("Graphics and Titles"), keys: [],
              run: () => graphicsPanel.newLayer("text", { orientation: "Vertical", text: qsTr("Text") }) },
            { id: "graphics.insertEmoji", label: qsTr("Insert Emoji…"), category: qsTr("Graphics and Titles"), keys: ["Ctrl+Shift+E"],
              run: () => { Ui.showPanel("program"); programPanel.openEmojiPicker() } },
            { id: "graphics.newRectangle", label: qsTr("New Layer > Rectangle"), category: qsTr("Graphics and Titles"), keys: ["Ctrl+Alt+R"],
              run: () => graphicsPanel.newLayer("shape", { shape: "Rectangle" }) },
            { id: "graphics.newEllipse", label: qsTr("New Layer > Ellipse"), category: qsTr("Graphics and Titles"), keys: ["Ctrl+Alt+E"],
              run: () => graphicsPanel.newLayer("shape", { shape: "Ellipse" }) },
            { id: "graphics.newLayerFromFile", label: qsTr("New Layer > From File…"), category: qsTr("Graphics and Titles"), keys: [],
              run: () => win.openFiles("layerFile", qsTr("New Layer from File"), false, qsTr("Images and Videos"), ["*.png", "*.jpg", "*.jpeg", "*.webp", "*.gif", "*.bmp", "*.tif", "*.tiff", "*.svg", "*.heic", "*.heif", "*.avif", "*.jxl", "*.tga", "*.ico", "*.icns", "*.psd", "*.exr", "*.dpx", "*.jp2", "*.mp4", "*.mov", "*.mkv", "*.webm", "*.m4v", "*.avi", "*.mxf"]) },
            { id: "graphics.newPolygon", label: qsTr("New Layer > Polygon"), category: qsTr("Graphics and Titles"), keys: [],
              run: () => graphicsPanel.newLayer("shape", { shape: "Polygon" }) },
            { id: "graphics.newStar", label: qsTr("New Layer > Star"), category: qsTr("Graphics and Titles"), keys: [],
              run: () => graphicsPanel.newLayer("shape", { shape: "Star" }) },
            { id: "graphics.alignLeft", label: qsTr("Align > Left"), category: qsTr("Graphics and Titles"), keys: [], enabled: () => graphicsPanel.graphicId !== 0, run: () => graphicsPanel.align("left") },
            { id: "graphics.alignHCenter", label: qsTr("Align > Center Horizontally"), category: qsTr("Graphics and Titles"), keys: [], enabled: () => graphicsPanel.graphicId !== 0, run: () => graphicsPanel.align("hcenter") },
            { id: "graphics.alignRight", label: qsTr("Align > Right"), category: qsTr("Graphics and Titles"), keys: [], enabled: () => graphicsPanel.graphicId !== 0, run: () => graphicsPanel.align("right") },
            { id: "graphics.alignTop", label: qsTr("Align > Top"), category: qsTr("Graphics and Titles"), keys: [], enabled: () => graphicsPanel.graphicId !== 0, run: () => graphicsPanel.align("top") },
            { id: "graphics.alignVCenter", label: qsTr("Align > Center Vertically"), category: qsTr("Graphics and Titles"), keys: [], enabled: () => graphicsPanel.graphicId !== 0, run: () => graphicsPanel.align("vcenter") },
            { id: "graphics.alignBottom", label: qsTr("Align > Bottom"), category: qsTr("Graphics and Titles"), keys: [], enabled: () => graphicsPanel.graphicId !== 0, run: () => graphicsPanel.align("bottom") },
            { id: "graphics.distributeH", label: qsTr("Distribute > Horizontally"), category: qsTr("Graphics and Titles"), keys: [], enabled: () => graphicsPanel.targetLayers().length >= 3, run: () => graphicsPanel.align("distributeH") },
            { id: "graphics.distributeV", label: qsTr("Distribute > Vertically"), category: qsTr("Graphics and Titles"), keys: [], enabled: () => graphicsPanel.targetLayers().length >= 3, run: () => graphicsPanel.align("distributeV") },
            { id: "graphics.bringToFront", label: qsTr("Arrange > Bring to Front"), category: qsTr("Graphics and Titles"), keys: ["Ctrl+Shift+]"], enabled: () => graphicsPanel.layerIndex >= 0, run: () => graphicsPanel.arrange("front") },
            { id: "graphics.bringForward", label: qsTr("Arrange > Bring Forward"), category: qsTr("Graphics and Titles"), keys: ["Ctrl+]"], enabled: () => graphicsPanel.layerIndex >= 0, run: () => graphicsPanel.arrange("forward") },
            { id: "graphics.sendBackward", label: qsTr("Arrange > Send Backward"), category: qsTr("Graphics and Titles"), keys: ["Ctrl+["], enabled: () => graphicsPanel.layerIndex >= 0, run: () => graphicsPanel.arrange("backward") },
            { id: "graphics.sendToBack", label: qsTr("Arrange > Send to Back"), category: qsTr("Graphics and Titles"), keys: ["Ctrl+Shift+["], enabled: () => graphicsPanel.layerIndex >= 0, run: () => graphicsPanel.arrange("back") },
            { id: "graphics.selectNextLayer", label: qsTr("Select > Select Next Layer"), category: qsTr("Graphics and Titles"), keys: ["Ctrl+Alt+]"], enabled: () => graphicsPanel.graphicId !== 0, run: () => graphicsPanel.selectLayer(1) },
            { id: "graphics.selectPreviousLayer", label: qsTr("Select > Select Previous Layer"), category: qsTr("Graphics and Titles"), keys: ["Ctrl+Alt+["], enabled: () => graphicsPanel.graphicId !== 0, run: () => graphicsPanel.selectLayer(-1) },
            { id: "clip.restoreCaptions", label: qsTr("Restore Captions from Graphic"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => timeline.clipKind(id) === "title"),
              run: () => { const made = timeline.restoreCaptionsFromGraphics(timeline.selection); if (made.length === 0) toast.show(qsTr("The selected graphics have no text to make captions from.")) } },
            { id: "graphics.upgradeCaption", label: qsTr("Upgrade Caption to Graphic"), category: qsTr("Graphics and Titles"), keys: [], enabled: () => Ui.selectedCaption !== 0,
              run: () => { if (timeline.upgradeCaptionsToGraphics([Ui.selectedCaption]).length) { Ui.selectedCaption = 0; Ui.effectControlsRequested() } } },
            { id: "graphics.exportTemplate", label: qsTr("Export As Motion Graphics Template…"), category: qsTr("Graphics and Titles"), keys: [], enabled: () => graphicsPanel.graphicId !== 0,
              run: () => win.saveFile("templateExport", qsTr("Export As Motion Graphics Template"), (timeline.clip(graphicsPanel.graphicId).name || "Graphic") + ".pgt", qsTr("A1Edit graphics templates"), ["*.pgt"]) },
            { id: "graphics.installTemplate", label: qsTr("Install Motion Graphics Template…"), category: qsTr("Graphics and Titles"), keys: [],
              run: () => win.openFiles("templateInstall", qsTr("Install Motion Graphics Template"), false, qsTr("Graphics templates"), ["*.pgt", "*.json", "*.mogrt"]) },
            { id: "graphics.replaceFonts", label: qsTr("Replace Fonts in Projects…"), category: qsTr("Graphics and Titles"), keys: [], run: () => win.dlg(replaceFontsLoader).openDialog() },
            // Keyframe interpolation for the selected keys (Effect Controls,
            // the timeline's rubber bands): unbound by default, ready for the
            // Keyboard Shortcuts editor, as Premiere leaves them.
            { id: "clip.rotateCW", label: qsTr("Rotate 90° Clockwise"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.some(id => timeline.clipIsVideo(id)), run: () => timeline.rotateClips(timeline.selection, 90) },
            { id: "clip.rotateCCW", label: qsTr("Rotate 90° Counterclockwise"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.some(id => timeline.clipIsVideo(id)), run: () => timeline.rotateClips(timeline.selection, -90) },
            { id: "clip.flipH", label: qsTr("Flip Horizontal"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.some(id => timeline.clipIsVideo(id)), run: () => timeline.flipClips(timeline.selection, true) },
            { id: "clip.flipV", label: qsTr("Flip Vertical"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.some(id => timeline.clipIsVideo(id)), run: () => timeline.flipClips(timeline.selection, false) },
            { id: "clip.kenBurns.zoomIn", label: qsTr("Ken Burns: Zoom In"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.some(id => timeline.clipIsVideo(id)), run: () => timeline.kenBurns(timeline.selection, "zoomIn") },
            { id: "clip.kenBurns.zoomOut", label: qsTr("Ken Burns: Zoom Out"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.some(id => timeline.clipIsVideo(id)), run: () => timeline.kenBurns(timeline.selection, "zoomOut") },
            { id: "clip.kenBurns.panLeft", label: qsTr("Ken Burns: Pan Left"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.some(id => timeline.clipIsVideo(id)), run: () => timeline.kenBurns(timeline.selection, "panLeft") },
            { id: "clip.kenBurns.panRight", label: qsTr("Ken Burns: Pan Right"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.some(id => timeline.clipIsVideo(id)), run: () => timeline.kenBurns(timeline.selection, "panRight") },
            { id: "clip.kenBurns.panUp", label: qsTr("Ken Burns: Pan Up"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.some(id => timeline.clipIsVideo(id)), run: () => timeline.kenBurns(timeline.selection, "panUp") },
            { id: "clip.kenBurns.panDown", label: qsTr("Ken Burns: Pan Down"), category: qsTr("Clip"), keys: [], enabled: () => timeline.selection.some(id => timeline.clipIsVideo(id)), run: () => timeline.kenBurns(timeline.selection, "panDown") },
            { id: "keyframes.easeIn", label: qsTr("Ease In"), category: qsTr("Keyframes"), keys: [], enabled: () => Ui.selectedKeys.length > 0, run: () => win.interpolateKeys(3) },
            { id: "keyframes.easeOut", label: qsTr("Ease Out"), category: qsTr("Keyframes"), keys: [], enabled: () => Ui.selectedKeys.length > 0, run: () => win.interpolateKeys(4) },
            { id: "keyframes.linear", label: qsTr("Linear"), category: qsTr("Keyframes"), keys: [], enabled: () => Ui.selectedKeys.length > 0, run: () => win.interpolateKeys(0) },
            { id: "keyframes.hold", label: qsTr("Hold"), category: qsTr("Keyframes"), keys: [], enabled: () => Ui.selectedKeys.length > 0, run: () => win.interpolateKeys(1) },
            { id: "keyframes.bezier", label: qsTr("Bezier"), category: qsTr("Keyframes"), keys: [], enabled: () => Ui.selectedKeys.length > 0, run: () => win.interpolateKeys(2) },
            { id: "keyframes.autoBezier", label: qsTr("Auto Bezier"), category: qsTr("Keyframes"), keys: [], enabled: () => Ui.selectedKeys.length > 0, run: () => win.interpolateKeys(5) },
            { id: "keyframes.continuousBezier", label: qsTr("Continuous Bezier"), category: qsTr("Keyframes"), keys: [], enabled: () => Ui.selectedKeys.length > 0, run: () => win.interpolateKeys(6) },
            { id: "effectControls.removeSelectedEffect", label: qsTr("Remove Selected Effect"), category: qsTr("Effect Controls"), keys: [], enabled: () => effectControlsPanel.selectedFx !== null && !effectControlsPanel.selectedFx.intrinsic,
              run: () => effectControlsPanel.removeSelectedEffect() },
            { id: "effectControls.effectEnabled", label: qsTr("Effect Enabled"), category: qsTr("Effect Controls"), keys: [], enabled: () => effectControlsPanel.selectedFx !== null,
              run: () => effectControlsPanel.toggleSelectedEffect() },
            { id: "effectControls.removeEffects", label: qsTr("Remove Effects"), category: qsTr("Effect Controls"), keys: [], enabled: () => timeline.selection.length > 0,
              run: () => {
                  if (timeline.removeAllEffects(timeline.selection) && (Ui.tool === "matteInclude" || Ui.tool === "matteExclude"))
                      Ui.tool = "select"
              } },
            { id: "effectControls.pinToClip", label: qsTr("Pin to Clip"), category: qsTr("Effect Controls"), keys: [], checked: () => effectControlsPanel.pinned,
              run: () => effectControlsPanel.pinned = !effectControlsPanel.pinned },
            { id: "effectControls.snap", label: qsTr("Snap"), category: qsTr("Effect Controls"), keys: [], checked: () => effectControlsPanel.snapKeys,
              run: () => effectControlsPanel.snapKeys = !effectControlsPanel.snapKeys },
            { id: "effectControls.audioUnits", label: qsTr("Show Audio Time Units"), category: qsTr("Effect Controls"), keys: [], checked: () => effectControlsPanel.audioUnits,
              run: () => effectControlsPanel.audioUnits = !effectControlsPanel.audioUnits },
            // Audio Playback: the panel's play button plays the clip's audio;
            // off, it's hidden and Ctrl+L does nothing here.
            { id: "effectControls.audioPlayback", label: qsTr("Audio Playback"), category: qsTr("Effect Controls"), keys: [], checked: () => prefs.ecAudioPlayback !== false,
              run: () => prefs.set("ecAudioPlayback", prefs.ecAudioPlayback === false) },
            { id: "effectControls.savePreset", label: qsTr("Save Preset…"), category: qsTr("Effect Controls"), keys: [], enabled: () => effectControlsPanel.selectedFx !== null,
              run: () => savePresetDialog.openDialog(effectControlsPanel.selectedEffect.clipId, [effectControlsPanel.selectedFx.index]) },
            { id: "effectControls.timelineView", label: qsTr("Show/Hide Timeline View"), category: qsTr("Effect Controls"), keys: [], run: () => effectControlsPanel.timelineView = !effectControlsPanel.timelineView },
            { id: "effectControls.filterKeyframed", label: qsTr("Show Only Keyframed Properties"), category: qsTr("Effect Controls"), keys: [], run: () => effectControlsPanel.onlyKeyframed = !effectControlsPanel.onlyKeyframed },
            { id: "captions.newTrack", label: qsTr("Add New Caption Track"), category: qsTr("Captions"), keys: ["Ctrl+Alt+A"],
              run: () => win.dlg(newCaptionsLoader).openNew() },
            { id: "new.captions", label: qsTr("Captions…"), category: qsTr("File"), keys: [], run: () => win.dlg(newCaptionsLoader).openNew() },
            { id: "captions.nextTrack", label: qsTr("Activate Next Caption Track"), category: qsTr("Captions"), keys: [], enabled: () => timeline.captionTracks.length > 1, run: () => timeline.activateCaptionTrack(1) },
            { id: "captions.previousTrack", label: qsTr("Activate Previous Caption Track"), category: qsTr("Captions"), keys: [], enabled: () => timeline.captionTracks.length > 1, run: () => timeline.activateCaptionTrack(-1) },
            { id: "view.colorComparison", label: qsTr("Color Comparison View"), category: qsTr("View"), keys: [],
              run: () => { if (program.compare && Ui.compareSource !== "") Ui.stopCompare(); else Ui.startCompare(Ui.compareSource !== "" ? Ui.compareSource : "ungraded", Ui.compareSource === "clip" ? Ui.compareClipId : Ui.compareMarkerFrame) } },
            { id: "markers.addColorReference", label: qsTr("Add Color Reference Marker"), category: qsTr("Markers"), keys: [],
              run: () => { if (timeline.addTypedMarker(program.position, "Color Reference")) Ui.startCompare("marker", program.position) } },
            { id: "markers.addChapter", label: qsTr("Add Chapter Marker"), category: qsTr("Markers"), keys: [], run: () => timeline.addTypedMarker(program.position, "Chapter") },
            { id: "markers.addFlashCue", label: qsTr("Add Flash Cue Marker"), category: qsTr("Markers"), keys: [], run: () => timeline.addTypedMarker(program.position, "Flash Cue") },
            { id: "markers.next", label: qsTr("Go to Next Marker"), category: qsTr("Markers"), keys: ["Shift+M"], run: () => program.seek(timeline.nextMarker(program.position)) },
            { id: "markers.previous", label: qsTr("Go to Previous Marker"), category: qsTr("Markers"), keys: ["Ctrl+Shift+M"], run: () => program.seek(timeline.previousMarker(program.position)) },
            // Graphics and Titles
            { id: "graphics.newTitle", label: qsTr("New Layer > Text"), category: qsTr("Graphics and Titles"), keys: ["Ctrl+T"],
              run: () => { if (timeline.addTitle(program.position, qsTr("Title"), Ui.stillFrames())) Ui.effectControlsRequested() } },
            // Playback
            // Voice-over, line by line (VoiceOverRecorder.qml).
            { id: "voiceOver.recordLine", label: qsTr("Record Voice-Over / Next Line"), category: qsTr("Playback"), keys: ["Alt+R"], run: () => {
                  if (!voiceOverRecorder.recordLine() && voiceOverRecorder.lineTrack() < 0)
                      toast.show(qsTr("Arm or target an audio track to record a voice-over")) } },
            { id: "voiceOver.redoLine", label: qsTr("Redo Voice-Over Line"), category: qsTr("Playback"), keys: ["Alt+Shift+R"],
              run: () => voiceOverRecorder.redoLine() },
            { id: "voiceOver.stop", label: qsTr("Stop Voice-Over Recording"), category: qsTr("Playback"), keys: ["Alt+Escape"],
              run: () => voiceOverRecorder.stopLines() },
            { id: "play.toggle", label: qsTr("Play-Stop Toggle"), category: qsTr("Playback"), keys: ["Space"], run: () => {
                  // Color Monitor's Clip mode: play the current clip in a loop.
                  if (Ui.colorClipRange && Ui.player() === program && !program.playing) { win.playClipLoop(); return }
                  Ui.player().togglePlay() } },
            { id: "play.shuttleLeft", label: qsTr("Shuttle Left"), category: qsTr("Playback"), keys: ["J"], run: () => Ui.trimMode && Ui.player() === program ? Ui.shuttleTrim(-1, false) : Ui.player().shuttle(-1) },
            { id: "play.shuttleStop", label: qsTr("Shuttle Stop"), category: qsTr("Playback"), keys: ["K"], run: () => Ui.trimMode && Ui.player() === program ? Ui.shuttleTrim(0, false) : Ui.player().shuttle(0) },
            { id: "play.shuttleRight", label: qsTr("Shuttle Right"), category: qsTr("Playback"), keys: ["L"], run: () => Ui.trimMode && Ui.player() === program ? Ui.shuttleTrim(1, false) : Ui.player().shuttle(1) },
            { id: "play.stepBack", label: qsTr("Step Back 1 Frame"), category: qsTr("Playback"), keys: ["Left"], run: () => Ui.player().step(-1) },
            { id: "play.stepForward", label: qsTr("Step Forward 1 Frame"), category: qsTr("Playback"), keys: ["Right"], run: () => Ui.player().step(1) },
            { id: "play.stepBackMany", label: qsTr("Step Back Many Frames"), category: qsTr("Playback"), keys: ["Shift+Left"], run: () => Ui.player().step(-prefs.playbackStepLarge) },
            { id: "play.stepForwardMany", label: qsTr("Step Forward Many Frames"), category: qsTr("Playback"), keys: ["Shift+Right"], run: () => Ui.player().step(prefs.playbackStepLarge) },
            { id: "play.previousEdit", label: qsTr("Go to Previous Edit Point"), category: qsTr("Playback"), keys: ["Up"], run: () => {
                  // Color Mode: the previous or next clip of the Clip Grid.
                  if (win.colorWorkspace && Ui.clipGrid && Ui.clipGrid.visible) { Ui.clipGrid.step(-1); return }
                   program.pause(); program.seek(timeline.nextTargetedEdit(program.position, false)) } },
            // Effect Controls' keyframe navigator as commands (Premiere has
            // them in Keyboard Shortcuts): the clip shown there, or the
            // first selected clip.
            { id: "keyframe.next", label: qsTr("Go to Next Keyframe"), category: qsTr("Effect Controls"), keys: [],
              run: () => { const id = effectControlsPanel.videoId || timeline.selection[0] || 0; if (id) { program.pause(); program.seek(timeline.nextKey(id, program.position, true)) } } },
            { id: "keyframe.previous", label: qsTr("Go to Previous Keyframe"), category: qsTr("Effect Controls"), keys: [],
              run: () => { const id = effectControlsPanel.videoId || timeline.selection[0] || 0; if (id) { program.pause(); program.seek(timeline.nextKey(id, program.position, false)) } } },
            { id: "keyframe.toggle", label: qsTr("Add or Remove Keyframe"), category: qsTr("Effect Controls"), keys: [],
              run: () => effectControlsPanel.toggleKeyAtPlayhead() },
            { id: "play.nextEdit", label: qsTr("Go to Next Edit Point"), category: qsTr("Playback"), keys: ["Down"], run: () => {
                  // Color Mode: the previous or next clip of the Clip Grid.
                  if (win.colorWorkspace && Ui.clipGrid && Ui.clipGrid.visible) { Ui.clipGrid.step(1); return }
                   program.pause(); program.seek(timeline.nextTargetedEdit(program.position, true)) } },
            // Color Mode: latch an Adjust control from the keyboard.
            { id: "color.latchContrast", label: qsTr("Latch Contrast"), category: qsTr("Color"), keys: [], run: () => Ui.colorPanel && Ui.colorPanel.latchKey("contrast") },
            { id: "color.latchExposure", label: qsTr("Latch Exposure"), category: qsTr("Color"), keys: [], run: () => Ui.colorPanel && Ui.colorPanel.latchKey("exposure") },
            { id: "color.latchTemperature", label: qsTr("Latch Temperature"), category: qsTr("Color"), keys: [], run: () => Ui.colorPanel && Ui.colorPanel.latchKey("temperature") },
            { id: "color.latchSaturation", label: qsTr("Latch Saturation"), category: qsTr("Color"), keys: [], run: () => Ui.colorPanel && Ui.colorPanel.latchKey("saturation") },
            { id: "color.latchSatShift", label: qsTr("Latch Sat Shift"), category: qsTr("Color"), keys: [], run: () => Ui.colorPanel && Ui.colorPanel.latchKey("satShift") },
            { id: "color.latchHueShift", label: qsTr("Latch Color Shift"), category: qsTr("Color"), keys: [], run: () => Ui.colorPanel && Ui.colorPanel.latchKey("hueShift") },
            { id: "color.latchLumShift", label: qsTr("Latch Lum Shift"), category: qsTr("Color"), keys: [], run: () => Ui.colorPanel && Ui.colorPanel.latchKey("lumShift") },
            { id: "color.latchTexture", label: qsTr("Latch Texture"), category: qsTr("Color"), keys: [], run: () => Ui.colorPanel && Ui.colorPanel.latchKey("texture") },
            { id: "color.latchSharpness", label: qsTr("Latch Sharpness"), category: qsTr("Color"), keys: [], run: () => Ui.colorPanel && Ui.colorPanel.latchKey("sharpness") },
            { id: "play.start", label: qsTr("Go to Sequence-Clip Start"), category: qsTr("Playback"), keys: ["Home"], run: () => Ui.player().seek(0) },
            { id: "play.end", label: qsTr("Go to Sequence-Clip End"), category: qsTr("Playback"), keys: ["End"], run: () => Ui.player().seek(Ui.player().duration) },
            { id: "play.inToOut", label: qsTr("Play In to Out"), category: qsTr("Playback"), keys: ["Ctrl+Shift+Space"],
              run: () => { const a = win.markOf("in"), b = win.markOf("out"); Ui.player().playRange(Math.max(0, a), b >= 0 ? b : Ui.player().duration) } },
            { id: "play.shuttleSlowLeft", label: qsTr("Shuttle Slow Left"), category: qsTr("Playback"), keys: ["Shift+J"], run: () => Ui.trimMode && Ui.player() === program ? Ui.shuttleTrim(-1, true) : Ui.player().shuttleSlow(-1) },
            { id: "play.shuttleSlowRight", label: qsTr("Shuttle Slow Right"), category: qsTr("Playback"), keys: ["Shift+L"], run: () => Ui.trimMode && Ui.player() === program ? Ui.shuttleTrim(1, true) : Ui.player().shuttleSlow(1) },
            // Audacity's Play-at-Speed, for transcribing: slower or faster, same pitch.
            { id: "play.atSpeed05", label: qsTr("Play at 50% Speed"), category: qsTr("Playback"), keys: [], run: () => Ui.player().playAtSpeed(0.5) },
            { id: "play.atSpeed075", label: qsTr("Play at 75% Speed"), category: qsTr("Playback"), keys: [], run: () => Ui.player().playAtSpeed(0.75) },
            { id: "play.atSpeed125", label: qsTr("Play at 125% Speed"), category: qsTr("Playback"), keys: [], run: () => Ui.player().playAtSpeed(1.25) },
            { id: "play.atSpeed15", label: qsTr("Play at 150% Speed"), category: qsTr("Playback"), keys: [], run: () => Ui.player().playAtSpeed(1.5) },
            { id: "play.inToOutRoll", label: qsTr("Play In to Out with Preroll/Postroll"), category: qsTr("Playback"), keys: ["Shift+Space"],
              run: () => {
                  const p = Ui.player(), f = Math.round(p.fps), a = win.markOf("in"), b = win.markOf("out")
                  p.playRange(Math.max(0, Math.max(0, a) - prefs.playbackPreroll * f), Math.min(p.duration, (b >= 0 ? b : p.duration) + prefs.playbackPostroll * f))
              } },
            { id: "play.toOut", label: qsTr("Play from Playhead to Out Point"), category: qsTr("Playback"), keys: ["Ctrl+Space"],
              run: () => { const p = Ui.player(), b = win.markOf("out"); p.playRange(p.position, b > p.position ? b : p.duration) } },
            { id: "play.nextEditAny", label: qsTr("Go to Next Edit Point on Any Track"), category: qsTr("Playback"), keys: ["Shift+Down"], run: () => { program.pause(); program.seek(timeline.nextEdit(program.position)) } },
            { id: "play.previousEditAny", label: qsTr("Go to Previous Edit Point on Any Track"), category: qsTr("Playback"), keys: ["Shift+Up"], run: () => { program.pause(); program.seek(timeline.previousEdit(program.position)) } },
            { id: "play.clipStart", label: qsTr("Go to Selected Clip Start"), category: qsTr("Playback"), keys: ["Shift+Home"], enabled: () => timeline.selection.length > 0,
              run: () => { program.pause(); program.seek(Math.min(...timeline.selection.map(id => timeline.clip(id).start))) } },
            { id: "play.clipEnd", label: qsTr("Go to Selected Clip End"), category: qsTr("Playback"), keys: ["Shift+End"], enabled: () => timeline.selection.length > 0,
              run: () => { program.pause(); program.seek(Math.max(...timeline.selection.map(id => { const c = timeline.clip(id); return c.start + c.length })) - 1) } },
            { id: "play.toggleScrubAudio", label: qsTr("Toggle Audio During Scrubbing"), category: qsTr("Playback"), keys: ["Shift+S"],
              run: () => { prefs.set("audioScrub", !prefs.audioScrub); toast.show(prefs.audioScrub ? qsTr("Audio plays while scrubbing") : qsTr("Scrubbing is silent")) } },
            { id: "play.around", label: qsTr("Play Around"), category: qsTr("Playback"), keys: ["Shift+K"],
              run: () => { const p = Ui.player(), f = Math.round(p.fps); p.playRange(Math.max(0, p.position - prefs.playbackPreroll * f), p.position + prefs.playbackPostroll * f) } },
            // Tools
            { id: "tool.select", label: qsTr("Selection Tool"), category: qsTr("Tools"), keys: ["V"], run: () => Ui.tool = "select" },
            { id: "tool.trackForward", label: qsTr("Track Select Forward Tool"), category: qsTr("Tools"), keys: ["A"], run: () => Ui.tool = "trackForward" },
            { id: "tool.trackBackward", label: qsTr("Track Select Backward Tool"), category: qsTr("Tools"), keys: ["Shift+A"], run: () => Ui.tool = "trackBackward" },
            { id: "tool.ripple", label: qsTr("Ripple Edit Tool"), category: qsTr("Tools"), keys: ["B"], run: () => Ui.tool = "ripple" },
            { id: "tool.roll", label: qsTr("Rolling Edit Tool"), category: qsTr("Tools"), keys: ["N"], run: () => Ui.tool = "roll" },
            { id: "tool.razor", label: qsTr("Razor Tool"), category: qsTr("Tools"), keys: ["C"], run: () => Ui.tool = "razor" },
            { id: "tool.slip", label: qsTr("Slip Tool"), category: qsTr("Tools"), keys: ["Y"], run: () => Ui.tool = "slip" },
            { id: "tool.hand", label: qsTr("Hand Tool"), category: qsTr("Tools"), keys: ["H"], run: () => Ui.tool = "hand" },
            { id: "tool.type", label: qsTr("Type Tool"), category: qsTr("Tools"), keys: ["T"], run: () => Ui.tool = "type" },
            { id: "tool.rateStretch", label: qsTr("Rate Stretch Tool"), category: qsTr("Tools"), keys: ["R"], run: () => Ui.tool = "rateStretch" },
            { id: "tool.slide", label: qsTr("Slide Tool"), category: qsTr("Tools"), keys: ["U"], run: () => Ui.tool = "slide" },
            { id: "tool.pen", label: qsTr("Pen Tool"), category: qsTr("Tools"), keys: ["P"], run: () => Ui.tool = "pen" },
            { id: "tool.zoom", label: qsTr("Zoom Tool"), category: qsTr("Tools"), keys: ["Z"], run: () => Ui.tool = "zoom" },
            { id: "tool.rectangle", label: qsTr("Rectangle Tool"), category: qsTr("Tools"), keys: [], run: () => Ui.tool = "rectangle" },
            { id: "tool.ellipse", label: qsTr("Ellipse Tool"), category: qsTr("Tools"), keys: [], run: () => Ui.tool = "ellipse" },
            { id: "tool.polygon", label: qsTr("Polygon Tool"), category: qsTr("Tools"), keys: [], run: () => Ui.tool = "polygon" },
            { id: "tool.objectMask", label: qsTr("Object Mask Tool"), category: qsTr("Tools"), keys: [], run: () => Ui.tool = "objectMask" },
            { id: "tool.verticalType", label: qsTr("Vertical Type Tool"), category: qsTr("Tools"), keys: [], run: () => Ui.tool = "verticalType" },
            // View
            { id: "view.safeMargins", label: qsTr("Safe Margins"), category: qsTr("View"), keys: [], run: () => Ui.safeMargins = !Ui.safeMargins },
            { id: "view.proxies", label: qsTr("Toggle Proxies"), category: qsTr("View"), keys: [], run: () => program.useProxies = !program.useProxies },
            { id: "view.resolutionAuto", label: qsTr("Playback Resolution: Auto"), category: qsTr("View"), keys: [], run: () => Ui.player().resolution = 0 },
            { id: "view.resolutionFull", label: qsTr("Playback Resolution: Full"), category: qsTr("View"), keys: [], run: () => Ui.player().resolution = 1 },
            { id: "view.resolutionHalf", label: qsTr("Playback Resolution: 1/2"), category: qsTr("View"), keys: [], run: () => Ui.player().resolution = 2 },
            { id: "view.resolutionQuarter", label: qsTr("Playback Resolution: 1/4"), category: qsTr("View"), keys: [], run: () => Ui.player().resolution = 4 },
            // Window
            { id: "window.maximize", label: qsTr("Maximize or Restore Frame Under Cursor"), category: qsTr("Window"), keys: ["`"],
              run: () => Ui.maximizedPanel = Ui.maximizedPanel !== "" ? "" : (Ui.hoveredPanel || Ui.activePanel) },
            { id: "window.maximizeActive", label: qsTr("Maximize or Restore Active Frame"), category: qsTr("Window"), keys: ["Shift+`"],
              run: () => Ui.maximizedPanel = Ui.maximizedPanel !== "" ? "" : Ui.activePanel },
            { id: "window.project", label: qsTr("Project"), category: qsTr("Window"), keys: ["Shift+1"], run: () => { Ui.showPanel("project"); Ui.focusPanelSearch("project") } },
            { id: "window.source", label: qsTr("Source Monitor"), category: qsTr("Window"), keys: ["Shift+2"], run: () => { Ui.showPanel("source"); Ui.activeMonitor = "source" } },
            { id: "window.voiceEditor", label: qsTr("Voice Editor"), category: qsTr("Window"), keys: [],
              run: () => win.openVoiceSequence() },
            // Its own id: sharing "clip.mergeClips" made the Clip menu's
            // Merge Clips… run this instead, merging timeline audio.
            { id: "audio.mergeRecordings", label: qsTr("Merge Audio Clips"), category: qsTr("Clip"), keys: [],
              enabled: () => !voiceSession.busy && timeline.selection.filter(id => !timeline.clipIsVideo(id)).length > 1,
              run: () => voiceSession.mergeClips(timeline.selection.filter(id => !timeline.clipIsVideo(id)), project.recordingsFolder()) },
            { id: "window.timeline", label: qsTr("Timeline"), category: qsTr("Window"), keys: ["Shift+3"],
              run: () => { if (Ui.activePanel === "timeline" && Ui.panelShown("timeline")) timelinePanel.revealPlayhead(); else Ui.showPanel("timeline") } },
            { id: "window.program", label: qsTr("Program Monitor"), category: qsTr("Window"), keys: ["Shift+4"], run: () => { Ui.showPanel("program"); Ui.activeMonitor = "program" } },
            { id: "window.effectControls", label: qsTr("Effect Controls"), category: qsTr("Window"), keys: ["Shift+5"], run: () => { Ui.showPanel("effectControls"); Ui.focusPanelSearch("effectControls") } },
            { id: "window.audioMixer", label: qsTr("Audio Track Mixer"), category: qsTr("Window"), keys: ["Shift+6"], run: () => { Ui.showPanel("mixer"); Ui.focusPanelSearch("mixer") } },
            { id: "window.audioAnalysis", label: qsTr("Audio Analysis"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("audioAnalysis"); Ui.focusPanelSearch("audioAnalysis") } },
            { id: "window.stockAudio", label: qsTr("Stock Audio"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("stockAudio"); Ui.focusPanelSearch("stockAudio") } },
            { id: "window.gifs", label: qsTr("GIFs"), category: qsTr("Window"), keys: [], run: () => Ui.ensurePanel("gifs").open() },
            { id: "window.stockImages", label: qsTr("Stock Images"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("stockImages"); Ui.focusPanelSearch("stockImages") } },
            { id: "window.effects", label: qsTr("Effects"), category: qsTr("Window"), keys: ["Shift+7"], run: () => { Ui.showPanel("effects"); Ui.focusPanelSearch("effects") } },
            { id: "window.essentialGraphics", label: qsTr("Graphics Studio"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("graphics"); Ui.focusPanelSearch("graphics") } },
            { id: "window.history", label: qsTr("History"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("history"); Ui.focusPanelSearch("history") } },
            { id: "workspace.editing", label: qsTr("Editing Workspace"), category: qsTr("Workspaces"), keys: [], run: () => win.switchWorkspace("editing") },
            { id: "workspace.assembly", label: qsTr("Assembly Workspace"), category: qsTr("Workspaces"), keys: [], run: () => win.switchWorkspace("assembly") },
            { id: "workspace.color", label: qsTr("Color Workspace"), category: qsTr("Workspaces"), keys: [], run: () => win.switchWorkspace("color") },
            { id: "workspace.effects", label: qsTr("Effects Workspace"), category: qsTr("Workspaces"), keys: [], run: () => win.switchWorkspace("effects") },
            { id: "workspace.audio", label: qsTr("Audio Workspace"), category: qsTr("Workspaces"), keys: [], run: () => win.switchWorkspace("audio") },
            { id: "workspace.graphics", label: qsTr("Graphics Workspace"), category: qsTr("Workspaces"), keys: [], run: () => win.switchWorkspace("graphics") },
            { id: "workspace.reset", label: qsTr("Reset to Saved Layout"), category: qsTr("Workspaces"), keys: ["Alt+Shift+0"], run: () => {
                  // General > Show warning dialog on workspace reset.
                  if (!prefs.generalWorkspaceResetWarning) {
                      Ui.resetWorkspace(); win.applySizes()
                      return
                  }
                  confirm.ask(qsTr("Reset Workspace"), qsTr("Reset the current workspace to its saved layout? Panels you have moved go back."),
                              qsTr("Yes"), () => { Ui.resetWorkspace(); win.applySizes() },
                              qsTr("Yes, Don't Ask Again"), () => { prefs.set("generalWorkspaceResetWarning", false); Ui.resetWorkspace(); win.applySizes() })
              } },
            { id: "workspace.export", label: qsTr("Export Workspace…"), category: qsTr("Workspaces"), keys: [],
              run: () => win.chooseFile(true, qsTr("Export Workspace"), Ui.projectWorkspace().name + ".a1workspace", qsTr("Workspace"), ["*.a1workspace", "*.json"],
                                        (path) => { if (prefs.writeJsonFile(path, Ui.workspaceFile(win.currentSizes()))) toast.show(qsTr("Workspace exported")) }) },
            { id: "workspace.import", label: qsTr("Import Workspace…"), category: qsTr("Workspaces"), keys: [],
              run: () => win.chooseFile(false, qsTr("Import Workspace"), "", qsTr("Workspace"), ["*.a1workspace", "*.json"], (path) => {
                  if (!Ui.importWorkspaceFile(prefs.readJsonFile(path)))
                      toast.show(qsTr("That file isn't an A1Edit workspace"))
              }) },
            { id: "workspace.saveChanges", label: qsTr("Save Changes to this Workspace"), category: qsTr("Workspaces"), keys: [],
              run: () => { Ui.saveWorkspaceChanges(win.currentSizes()); toast.show(qsTr("Saved the %1 workspace").arg(Ui.projectWorkspace().name)) } },
            { id: "workspace.saveAs", label: qsTr("Save as New Workspace…"), category: qsTr("Workspaces"), keys: [],
              run: () => prompt.ask(qsTr("New Workspace"), qsTr("My Workspace"), (name) => { if (name.trim() !== "") Ui.saveWorkspaceAs(name.trim(), win.currentSizes()) }) },
            // Audio Clip Effect Editor: the selected audio clip's effects (or
            // the one under the playhead on the targeted track), one at a time.
            { id: "window.audioClipEffectEditor", label: qsTr("Audio Clip Effect Editor"), category: qsTr("Window"), keys: [],
              run: () => {
                  let id = timeline.selection.find(i => { const c = timeline.clip(i); return c.clipId && !c.isVideo })
                  if (!id && timeline.audioTarget >= 0)
                      id = timeline.clipAt(timeline.audioTarget, program.position)
                  const c = id ? timeline.clip(id) : null
                  if (!c || !c.clipId || c.isVideo) {
                      toast.show(qsTr("Select an audio clip first."))
                      return
                  }
                  const list = c.effects || []
                  const fx = list.find(e => !e.intrinsic) || list[0]
                  if (fx)
                      trackFxEditor.showClip(id, fx.index)
              } },
            { id: "window.clipMixer", label: qsTr("Audio Clip Mixer"), category: qsTr("Window"), keys: ["Shift+9"], run: () => { Ui.showPanel("clipMixer"); Ui.focusPanelSearch("clipMixer") } },
            { id: "window.sound", label: qsTr("Essential Sound"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("sound"); Ui.focusPanelSearch("sound") } },
            // Audio Track Mixer panel. Loop and Meter Input(s) Only share
            // their keys with Unlink and Clear In, so they come in through
            // panelKeys while the mixer is the active panel.
            { id: "mixer.showHideTracks", label: qsTr("Show/Hide Tracks…"), category: qsTr("Audio Track Mixer"), keys: ["Ctrl+Alt+T"],
              run: () => { Ui.showPanel("mixer"); mixerTracksDialog.open() } },
            // Effect Controls: play only the selected clip's audio, looped
            // when Loop During Audio-Only Playback is on (Ctrl+L in the panel).
            { id: "effectControls.playAudio", label: qsTr("Play Only the Audio for This Clip"), category: qsTr("Effect Controls"), keys: [], run: () => effectControlsPanel.playAudio() },
            { id: "effectControls.loopAudio", label: qsTr("Loop During Audio-Only Playback"), category: qsTr("Effect Controls"), keys: [], checked: () => prefs.ecLoopAudio === true, run: () => prefs.set("ecLoopAudio", !prefs.ecLoopAudio) },
            { id: "mixer.loop", label: qsTr("Loop"), category: qsTr("Audio Track Mixer"), keys: [], checked: () => program.loop, run: () => program.loop = !program.loop },
            { id: "mixer.meterInputs", label: qsTr("Meter Input(s) Only"), category: qsTr("Audio Track Mixer"), keys: [],
              checked: () => prefs.audioMeterInputs === true, run: () => prefs.set("audioMeterInputs", !prefs.audioMeterInputs) },
            // A track in Write drops to Touch when playback stops, so the
            // next pass doesn't write over the first.
            { id: "mixer.touchAfterWrite", label: qsTr("Switch to Touch after Write"), category: qsTr("Audio Track Mixer"), keys: [],
              checked: () => prefs.mixerTouchAfterWrite === true, run: () => prefs.set("mixerTouchAfterWrite", !prefs.mixerTouchAfterWrite) },
            { id: "clip.frameHoldOptions", label: qsTr("Frame Hold Options…"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => timeline.clipIsVideo(id)), run: () => frameHoldDialog.openFor(timeline.selection) },
            { id: "clip.sourceSettings", label: qsTr("Source Settings…"), category: qsTr("Clip"), keys: [],
              run: () => sourceSettingsDialog.openFor(Ui.activePanel === "project" ? Ui.projectSelection.slice()
                                                      : timeline.selection.map(id => timeline.clipPath(id))) },
            { id: "clip.fieldOptions", label: qsTr("Field Options…"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => timeline.clipIsVideo(id)), run: () => fieldOptionsDialog.openFor(timeline.selection) },
            { id: "clip.addFrameHold", label: qsTr("Add Frame Hold"), category: qsTr("Clip"), keys: [], run: () => timeline.addFrameHold(program.position) },
            { id: "clip.insertFrameHold", label: qsTr("Insert Frame Hold Segment"), category: qsTr("Clip"), keys: [], run: () => timeline.insertFrameHold(program.position, -1) },
            { id: "clip.scaleToFrame", label: qsTr("Scale to Frame Size"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => timeline.clipIsVideo(id)),
              run: () => {
                  const ids = timeline.selection.filter(id => timeline.clipIsVideo(id))
                  const c = timeline.clip(ids[0])
                  const on = c.fit < 0 ? prefs.mediaScaling === "fit" : c.fit === 1
                  timeline.setClipValue(ids, "fit", on ? 0 : 1)
              } },
            { id: "clip.fitToFrame", label: qsTr("Fit to Frame"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => timeline.clipIsVideo(id)), run: () => timeline.fitToFrame(timeline.selection.filter(id => timeline.clipIsVideo(id)), false) },
            { id: "clip.fillFrame", label: qsTr("Fill Frame"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => timeline.clipIsVideo(id)), run: () => timeline.fitToFrame(timeline.selection.filter(id => timeline.clipIsVideo(id)), true) },
            { id: "clip.setToFrame", label: qsTr("Set to Frame Size"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => timeline.clipIsVideo(id)), run: () => timeline.setToFrameSize(timeline.selection.filter(id => timeline.clipIsVideo(id))) },
            { id: "clip.breakoutMono", label: qsTr("Breakout to Mono"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.some(id => !timeline.clipIsVideo(id)),
              run: () => { for (const id of timeline.selection.filter(id => !timeline.clipIsVideo(id))) timeline.breakoutToMono(id) } },
            // Two or more mics of one conversation: each dips where another
            // is the one speaking.
            { id: "clip.separateCrosstalk", label: qsTr("Separate Crosstalk"), category: qsTr("Clip"), keys: [],
              enabled: () => timeline.selection.filter(id => !timeline.clipIsVideo(id)).length >= 2,
              run: () => { win.crosstalkPending = timeline.separateCrosstalkLater(timeline.selection.filter(id => !timeline.clipIsVideo(id))) } },
            { id: "clip.interpret", label: qsTr("Interpret Footage…"), category: qsTr("Clip"), keys: [],
              enabled: () => Ui.selectedMedia !== "" && !Ui.selectedMedia.startsWith("sequence://") && !Ui.selectedMedia.startsWith("subclip://"),
              run: () => interpretDialog.openFor(Ui.projectSelection.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://")).length
                                                 ? Ui.projectSelection.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://"))
                                                 : [Ui.selectedMedia]) },
            { id: "clip.createMulticam", label: qsTr("Create Multi-Camera Source Sequence…"), category: qsTr("Clip"), keys: [],
              enabled: () => Ui.projectSelection.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://")).length >= 2,
              run: () => win.dlg(multicamLoader).openFor(Ui.projectSelection.filter(k => !k.startsWith("bin:") && !k.startsWith("sequence://") && !k.startsWith("subclip://"))) },
            { id: "view.beforeAfter", label: qsTr("Before/After Split"), category: qsTr("View"), keys: [],
              run: () => { Ui.compareSource = ""; program.compareEffect = ({}); program.compare = !program.compare } },
            { id: "view.comparison", label: qsTr("Comparison View"), category: qsTr("View"), keys: [],
              run: () => { Ui.comparisonView = !Ui.comparisonView; if (Ui.comparisonView && Ui.referenceFrame === "") commands.run("view.setReference") } },
            { id: "view.setReference", label: qsTr("Set Reference Frame"), category: qsTr("View"), keys: [],
              run: () => {
                  const path = prefs.cacheDirectory + "/reference-" + Date.now() + ".png"
                  // Rendered and written on a worker; program.frameSaved sets it.
                  win.referencePending = { path: path, at: program.position }
                  if (!program.saveFrameLater(path))
                      win.referencePending = null
              } },
            { id: "multicam.view", label: qsTr("Multi-Camera View"), category: qsTr("View"), keys: ["Shift+0"], run: () => { Ui.multicamView = !Ui.multicamView; if (Ui.multicamView) Ui.showPanel("program") } },
            { id: "multicam.angle1", label: qsTr("Camera 1"), category: qsTr("Multi-Camera"), keys: ["1"], run: () => win.cutToAngle(0) },
            { id: "multicam.angle2", label: qsTr("Camera 2"), category: qsTr("Multi-Camera"), keys: ["2"], run: () => win.cutToAngle(1) },
            { id: "multicam.angle3", label: qsTr("Camera 3"), category: qsTr("Multi-Camera"), keys: ["3"], run: () => win.cutToAngle(2) },
            { id: "multicam.angle4", label: qsTr("Camera 4"), category: qsTr("Multi-Camera"), keys: ["4"], run: () => win.cutToAngle(3) },
            { id: "multicam.angle5", label: qsTr("Camera 5"), category: qsTr("Multi-Camera"), keys: ["5"], run: () => win.cutToAngle(4) },
            { id: "multicam.angle6", label: qsTr("Camera 6"), category: qsTr("Multi-Camera"), keys: ["6"], run: () => win.cutToAngle(5) },
            { id: "multicam.angle7", label: qsTr("Camera 7"), category: qsTr("Multi-Camera"), keys: ["7"], run: () => win.cutToAngle(6) },
            { id: "multicam.angle8", label: qsTr("Camera 8"), category: qsTr("Multi-Camera"), keys: ["8"], run: () => win.cutToAngle(7) },
            { id: "multicam.angle9", label: qsTr("Camera 9"), category: qsTr("Multi-Camera"), keys: ["9"], run: () => win.cutToAngle(8) },
            { id: "clip.makeSubclip", label: qsTr("Make Subclip…"), category: qsTr("Clip"), keys: ["Ctrl+U"],
              enabled: () => session.sourcePath !== "",
              run: () => commands.run("internal.makeSubclip:" + session.sourcePath) },
            { id: "window.browser", label: qsTr("Media Browser"), category: qsTr("Window"), keys: ["Shift+8"], run: () => { Ui.showPanel("browser"); Ui.focusPanelSearch("browser") } },
            { id: "window.reference", label: qsTr("Reference Monitor"), category: qsTr("Window"), keys: [], run: () => { if (Ui.referenceFrame === "") commands.run("view.setReference"); Ui.showPanel("reference") } },
            { id: "window.info", label: qsTr("Info"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("info"); Ui.focusPanelSearch("info") } },
            { id: "window.motion", label: qsTr("Motion"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("motion"); Ui.focusPanelSearch("motion") } },
            { id: "window.imageEditor", label: qsTr("Image Editor"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("imageEditor"); Ui.focusPanelSearch("imageEditor") } },
            { id: "window.metadata", label: qsTr("Metadata"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("metadata"); Ui.focusPanelSearch("metadata") } },
            { id: "window.events", label: qsTr("Events"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("events"); Ui.focusPanelSearch("events") } },
            { id: "window.properties", label: qsTr("Properties"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("properties"); Ui.focusPanelSearch("properties") } },
            { id: "window.clipGrid", label: qsTr("Clip Grid"), category: qsTr("Window"), keys: [], run: () => Ui.showPanel("clipGrid") },
            { id: "window.colorManagement", label: qsTr("Color Management"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("colorManagement"); Ui.focusPanelSearch("colorManagement") } },
            { id: "window.graphicsTemplates", label: qsTr("Graphics Templates"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("templates"); Ui.focusPanelSearch("templates") } },
            { id: "window.progress", label: qsTr("Progress"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("progress"); Ui.focusPanelSearch("progress") } },
            { id: "window.text", label: qsTr("Text"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("text"); Ui.focusPanelSearch("text") } },
            { id: "captions.add", label: qsTr("Add Caption"), category: qsTr("Captions"), keys: ["Ctrl+Alt+C"],
              run: () => { const id = timeline.addCaption(program.position, Math.round(3 * timeline.fps), qsTr("New caption")); Ui.showPanel("text"); Ui.captionEditRequested(id) } },
            { id: "captions.import", label: qsTr("Import Captions (SRT)…"), category: qsTr("Captions"), keys: [],
              run: () => win.openFiles("srt", qsTr("Import Captions"), false, qsTr("Caption files"), ["*.srt", "*.vtt", "*.scc", "*.mcc", "*.stl", "*.xml", "*.dfxp", "*.ttml", "*.SRT", "*.VTT", "*.SCC", "*.MCC", "*.STL", "*.XML", "*.DFXP", "*.TTML"]) },
            { id: "captions.export", label: qsTr("Export Captions (SRT)…"), category: qsTr("Captions"), keys: [], enabled: () => timeline.captions.length > 0,
              run: () => win.saveFile("srtExport", qsTr("Export Captions"), timeline.activeName + ".srt", qsTr("SubRip captions"), ["*.srt"]) },
            { id: "captions.exportTxt", label: qsTr("Export Captions as Text (TXT)…"), category: qsTr("Captions"), keys: [], enabled: () => timeline.captions.length > 0,
              run: () => win.saveFile("captionsTxt", qsTr("Export Captions"), timeline.activeName + ".txt", qsTr("Plain text"), ["*.txt"]) },
            { id: "captions.exportCsv", label: qsTr("Export Captions as CSV…"), category: qsTr("Captions"), keys: [], enabled: () => timeline.captions.length > 0,
              run: () => win.saveFile("captionsCsv", qsTr("Export Captions"), timeline.activeName + ".csv", qsTr("Comma-separated values"), ["*.csv"]) },
            { id: "captions.split", label: qsTr("Split Caption"), category: qsTr("Captions"), keys: [],
              enabled: () => timeline.captions.some(c => program.position > c.start && program.position < c.start + c.duration),
              run: () => { const c = timeline.captions.find(c => program.position > c.start && program.position < c.start + c.duration); if (c) Ui.selectedCaption = timeline.splitCaption(c.id, program.position) || Ui.selectedCaption } },
            { id: "captions.merge", label: qsTr("Merge Captions"), category: qsTr("Captions"), keys: [], enabled: () => Ui.pickedCaptions.length > 1,
              run: () => { const id = timeline.mergeCaptions(Ui.pickedCaptions); if (id > 0) { Ui.selectedCaption = id; Ui.pickedCaptions = [id] } } },
            { id: "captions.shift", label: qsTr("Shift Captions…"), category: qsTr("Captions"), keys: [], enabled: () => timeline.captions.length > 0,
              run: () => prompt.ask(Ui.pickedCaptions.length > 1 ? qsTr("Shift %n selected caption(s) by (frames, negative for earlier)", "", Ui.pickedCaptions.length)
                                                                 : qsTr("Shift every caption by (frames, negative for earlier)"), "0",
                                    (text) => { const n = parseInt(text); if (!isNaN(n) && n !== 0) { const moved = timeline.shiftCaptions(Ui.pickedCaptions.length > 1 ? Ui.pickedCaptions : [], n); toast.show(qsTr("Shifted %n caption(s)", "", moved)) } }) },
            { id: "file.sendToEncoder", label: qsTr("Send to A1 Export Manager"), category: qsTr("File"), keys: ["Alt+Shift+M"], enabled: () => timeline.duration > 0,
              run: () => { const exportDialog = win.exportDlg(); if (!exportDialog.visible) exportDialog.open(); exportDialog.sendToQueue(); toast.show(qsTr("Queued %1").arg(exportDialog.outputPath.split("/").pop())) } },
            { id: "file.exportAle", label: qsTr("Avid Log Exchange…"), category: qsTr("File"), keys: [], enabled: () => timeline.duration > 0,
              run: () => win.saveFile("ale", qsTr("Export Avid Log Exchange"), timeline.activeName + ".ale", qsTr("Avid Log Exchange"), ["*.ale"]) },
            { id: "file.exportAaf", label: qsTr("AAF…"), category: qsTr("File"), keys: [], enabled: () => timeline.duration > 0,
              run: () => win.saveFile("aaf", qsTr("Export AAF"), timeline.activeName + ".aaf", qsTr("Advanced Authoring Format"), ["*.aaf"]) },
            { id: "file.quickExport", label: qsTr("Quick Export…"), category: qsTr("File"), keys: [], enabled: () => timeline.duration > 0,
              run: () => quickExportDialog.openNow() },
            { id: "file.watchFolders", label: qsTr("Watch Folders…"), category: qsTr("File"), keys: [], run: () => watchFoldersDialog.openNow() },
            { id: "file.importEdlXml", label: qsTr("Import EDL, XML or AAF…"), category: qsTr("File"), keys: [],
              run: () => win.chooseFile(false, qsTr("Import EDL, Final Cut Pro XML or AAF"), "", qsTr("EDL, XML and AAF"), ["*.edl", "*.EDL", "*.xml", "*.XML", "*.aaf", "*.AAF"],
                                        (path) => win.importSequenceList(path)) },
            { id: "file.exportEdl", label: qsTr("EDL…"), category: qsTr("File"), keys: [], enabled: () => timeline.duration > 0,
              run: () => win.saveFile("edl", qsTr("Export EDL"), timeline.activeName + ".edl", qsTr("CMX 3600 EDL"), ["*.edl"]) },
            { id: "file.exportXml", label: qsTr("Final Cut Pro XML…"), category: qsTr("File"), keys: [], enabled: () => timeline.duration > 0,
              run: () => win.saveFile("xml", qsTr("Export Final Cut Pro XML"), timeline.activeName + ".xml", qsTr("Final Cut Pro XML"), ["*.xml"]) },
            { id: "file.exportMarkers", label: qsTr("Markers…"), category: qsTr("File"), keys: [], enabled: () => timeline.markers.length > 0,
              run: () => win.saveFile("markers", qsTr("Export Markers"), timeline.activeName + " markers.csv", qsTr("Markers (CSV or HTML)"), ["*.csv", "*.html"]) },
            { id: "captions.toggle", label: qsTr("Show Captions"), category: qsTr("Captions"), keys: [], run: () => timeline.showCaptions = !timeline.showCaptions },
            { id: "window.markers", label: qsTr("Markers"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("markers"); Ui.focusPanelSearch("markers") } },
            { id: "audio.muteAll", label: qsTr("Mute All Audio"), category: qsTr("Audio"), keys: [],
              checked: () => prefs.playbackMonitorMute && prefs.playbackMuteScope === "all", run: () => win.setGlobalMute("all") },
            { id: "audio.muteSource", label: qsTr("Mute Source Monitor"), category: qsTr("Audio"), keys: [],
              checked: () => prefs.playbackMonitorMute && prefs.playbackMuteScope === "source", run: () => win.setGlobalMute("source") },
            { id: "audio.muteProgram", label: qsTr("Mute Program Monitor"), category: qsTr("Audio"), keys: [],
              checked: () => prefs.playbackMonitorMute && prefs.playbackMuteScope === "program", run: () => win.setGlobalMute("program") },
            { id: "window.sequenceIndex", label: qsTr("Sequence Index"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("sequenceIndex"); sequenceIndexPanel.focusField() } },
            { id: "window.search", label: qsTr("Search"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("search"); Ui.ensurePanel("search").focusField() } },
            { id: "lumetri.browseLook", label: qsTr("Browse for a Look…"), category: qsTr("Color"), keys: [],
              run: () => win.openFiles("look", qsTr("Choose a Look (.cube LUT or .look)"), false, qsTr("Looks"), ["*.cube", "*.CUBE", "*.look", "*.LOOK"]) },
            { id: "window.scopes", label: qsTr("Video Scopes"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("scopes"); Ui.focusPanelSearch("scopes") } },
            { id: "window.lumetri", label: qsTr("Color Studio"), category: qsTr("Window"), keys: [], run: () => { Ui.showPanel("lumetri"); Ui.focusPanelSearch("lumetri") } },
            { id: "effects.importPremiere", label: qsTr("Import Premiere Pro Presets…"), category: qsTr("File"), keys: [],
              run: () => win.openFiles("presets", qsTr("Import Presets"), true, qsTr("Presets"), ["*.prfpst", "*.PRFPST", "*.a1presets"]) },
            { id: "effects.exportPresets", label: qsTr("Export Effect Presets…"), category: qsTr("File"), keys: [],
              run: () => win.exportPresets([]) },
            { id: "window.home", label: qsTr("Home"), category: qsTr("Window"), keys: [], run: () => win.showHome = true },
            { id: "window.fullScreen", label: qsTr("Toggle Full Screen"), category: qsTr("Window"), keys: ["Ctrl+`"],
              run: () => win.visibility = win.visibility === Window.FullScreen ? Window.Windowed : Window.FullScreen },
            { id: "window.nextPanel", label: qsTr("Select Next Panel"), category: qsTr("Window"), keys: ["Ctrl+Shift+."], run: () => Ui.cyclePanel(1) },
            { id: "window.previousPanel", label: qsTr("Select Previous Panel"), category: qsTr("Window"), keys: ["Ctrl+Shift+,"], run: () => Ui.cyclePanel(-1) },
            { id: "workspace.slot7", label: qsTr("Workspace 7"), category: qsTr("Workspaces"), keys: ["Alt+Shift+7"], run: () => win.workspaceSlot(6) },
            { id: "workspace.slot8", label: qsTr("Workspace 8"), category: qsTr("Workspaces"), keys: ["Alt+Shift+8"], run: () => win.workspaceSlot(7) },
            { id: "workspace.slot9", label: qsTr("Workspace 9"), category: qsTr("Workspaces"), keys: ["Alt+Shift+9"], run: () => win.workspaceSlot(8) },
            ...screenCommands.list,
            ...collabCommands.list,
            // Help
            { id: "help.shortcuts", label: qsTr("Keyboard"), category: qsTr("Help"), keys: ["?"], run: () => win.dlg(keyboardLoader).open() },
            { id: "help.help", label: qsTr("A1Edit Help"), category: qsTr("Help"), keys: ["F1"], run: () => helpDialog.open() },
            { id: "help.about", label: qsTr("About A1Edit"), category: qsTr("Help"), keys: [], run: () => win.dlg(aboutLoader).open() },
            { id: "help.updates", label: qsTr("Check for Updates…"), category: qsTr("Help"), keys: [], enabled: () => updater.available, run: () => updater.checkNow() },
            { id: "help.compatibility", label: qsTr("System Compatibility Report"), category: qsTr("Help"), keys: [], run: () => prefs.checkCompatibility(true) },
            { id: "help.saveReport", label: qsTr("Save System Report…"), category: qsTr("Help"), keys: [],
              // A zip of the report, crash guard state, encoder trials and both
              // logs, to attach to an issue; a .txt name gets one text file.
              run: () => win.chooseFile(true, qsTr("Save System Report"), "a1edit-system-report.zip", qsTr("Zip archive"), ["*.zip", "*.txt"], (path) => {
                  toast.show(prefs.saveSystemReport(path) ? qsTr("Saved the system report to %1").arg(path) : qsTr("Couldn't write %1").arg(path))
              }) },
            { id: "general.escape", label: qsTr("Deselect / Selection Tool"), category: qsTr("Application"), keys: ["Escape"],
              run: () => { if (ScopeSource.picking) ScopeSource.cancelPick(); else if (timelinePanel.cancelDrag()) return; else if (Ui.scrubbing) Ui.scrubbing.cancelScrub(); else if (typeof screenTools !== "undefined" && screenTools.editing && screenTools.editing.clipId) screenTools.editing = { clipId: 0, index: -1 }; else if (Ui.maskDrawClip) Ui.maskDrawClip = 0; else if (Ui.maximizedPanel !== "") Ui.maximizedPanel = ""; else { Ui.tool = "select"; Ui.selectedGap = null; Ui.selectedEdits = []; timeline.clearSelection() } } },
            { id: "project.newBin", label: qsTr("New Bin"), category: qsTr("Project"), keys: ["Ctrl+/"], run: () => { if (Ui.activePanel === "effects") { effectsPanel.newCustomBin(); return } Ui.showPanel("project"); Ui.newBinRequested() } },
            { id: "project.listView", label: qsTr("List View"), category: qsTr("Project"), keys: ["Ctrl+PgUp"], run: () => Ui.projectViewRequested(true) },
            { id: "project.iconView", label: qsTr("Icon View"), category: qsTr("Project"), keys: ["Ctrl+PgDown"], run: () => Ui.projectViewRequested(false) },
            { id: "project.removeItem", label: qsTr("Clear Project Item"), category: qsTr("Project"), keys: [], run: () => win.removeProjectItem() },
            { id: "project.freeformView", label: qsTr("Freeform View"), category: qsTr("Project"), keys: [], run: () => { Ui.showPanel("project"); Ui.projectViewModeRequested("freeform") } },
            { id: "project.alignToGrid", label: qsTr("Align to Grid"), category: qsTr("Project"), keys: [], run: () => Ui.freeformArrangeRequested("align") },
            { id: "project.resetToGrid", label: qsTr("Reset to Grid"), category: qsTr("Project"), keys: [], run: () => Ui.freeformArrangeRequested("reset") },
            { id: "monitor.buttonEditor", label: qsTr("Button Editor…"), category: qsTr("View"), keys: [], run: () => Ui.buttonEditorRequested(Ui.activeMonitor) },
            { id: "view.rulers", label: qsTr("Show Rulers"), category: qsTr("View"), keys: [], run: () => prefs.set("programRulers", !prefs.programRulers) },
            { id: "view.guides", label: qsTr("Show Guides"), category: qsTr("View"), keys: ["Ctrl+;"], run: () => prefs.set("programGuides", !prefs.programGuides) },
            { id: "view.addGuide", label: qsTr("Add Guide…"), category: qsTr("View"), keys: [], run: () => Ui.addGuideRequested() },
            { id: "view.lockGuides", label: qsTr("Lock Guides"), category: qsTr("View"), keys: ["Ctrl+Alt+Shift+R"], run: () => prefs.set("programGuidesLocked", !prefs.programGuidesLocked) },
            { id: "view.clearGuides", label: qsTr("Clear Guides"), category: qsTr("View"), keys: [], run: () => programPanel.guides.clearGuides() },
            { id: "view.editGuides", label: qsTr("Edit Guides…"), category: qsTr("View"), keys: [], run: () => { Ui.showPanel("program"); editGuidesDialog.openFor(programPanel.guides) } },
            { id: "view.saveGuideTemplate", label: qsTr("Save Guides as Template…"), category: qsTr("View"), keys: [], enabled: () => programPanel.guides.guides.length > 0,
              run: () => prompt.ask(qsTr("Save Guides as Template"), qsTr("Guides %1").arg(programPanel.guides.userTemplates.length + 1), (name) => programPanel.guides.saveTemplate(name)) },
            { id: "view.importGuides", label: qsTr("Import Guides…"), category: qsTr("View"), keys: [], run: () => win.openFiles("importGuides", qsTr("Import Guides"), false, qsTr("Guides"), ["*.guides", "*.json"]) },
            { id: "view.exportGuides", label: qsTr("Export Guides…"), category: qsTr("View"), keys: [], enabled: () => programPanel.guides.guides.length > 0,
              run: () => win.saveFile("exportGuides", qsTr("Export Guides"), timeline.activeName + ".guides", qsTr("Guides"), ["*.guides"]) },
            { id: "view.snapGuides", label: qsTr("Snap in Program Monitor"), category: qsTr("View"), keys: [], run: () => prefs.set("programSnapGuides", !prefs.programSnapGuides) },
            { id: "view.grid", label: qsTr("Show Grid"), category: qsTr("View"), keys: ["Ctrl+'"], run: () => prefs.set("programGrid", !prefs.programGrid) }
        ]
        readonly property var byId: {
            const map = {}
            for (const c of list)
                map[c.id] = c
            return map
        }
        // Ids defined twice: the later one silently wins (Merge Clips once
        // ran the Voice Editor's merge). clip-menu checks this stays empty.
        readonly property var duplicateIds: {
            const seen = {}, twice = []
            for (const c of list) {
                if (seen[c.id])
                    twice.push(c.id)
                seen[c.id] = true
            }
            return twice
        }
        function label(id) { return byId[id] ? byId[id].label : id }
        function enabled(id) { const c = byId[id]; return !c || !c.enabled || c.enabled() }
        // Panel shortcuts: a key bound to a global command does the panel's
        // own command while that panel is active, as in Premiere.
        readonly property var panelKeys: ({ mixer: { "clip.toggleLink": "mixer.loop", "markers.clearIn": "mixer.meterInputs" },
                                            effectControls: { "clip.toggleLink": "effectControls.loopAudio" } })
        function runKey(id) {
            const own = panelKeys[Ui.activePanel]
            run(own && own[id] ? own[id] : id)
        }
        function run(id) {
            if (id === "internal.browseExport") {
                win.saveFile("export", qsTr("Export Media"), exportDialog.outputPath.split("/").pop(), exportDialog.preset.kind === "audio" ? qsTr("Audio") : qsTr("Video"), ["*." + exporter.extensionFor(exportDialog.presetId)])
                return
            }
            if (id === "internal.confirmOverwrite") {
                confirm.ask(qsTr("Replace the existing file?"), exportDialog.outputPath, qsTr("Replace"),
                            () => exportDialog.start())
                return
            }
            if (id === "internal.relinkFolder") {
                win.openFolder("relink", qsTr("Search for offline media in…"))
                return
            }
            if (id.startsWith("internal.locate:")) {
                win.pendingLocate = id.substring(16)
                win.openFiles("locate", qsTr("Locate %1").arg(win.pendingLocate.split("/").pop()), false, qsTr("Media"), win.mediaPatterns)
                return
            }
            if (id === "internal.saveTemplate") {
                const graphic = timeline.selection.find(i => timeline.clipKind(i) === "title")
                if (graphic)
                    prompt.ask(qsTr("Save as Template"), timeline.clip(graphic).name, (text) => library.saveTemplate(text, graphic))
                return
            }
            if (id.startsWith("internal.savePreset:")) {
                const parts = id.split(":")
                const clipId = parseInt(parts[1])
                const indexes = parts[2].split(",").map(s => parseInt(s)).filter(n => !isNaN(n))
                if (indexes.length > 0)
                    savePresetDialog.openDialog(clipId, indexes)
                return
            }
            if (id.startsWith("internal.renameEffect:")) {
                const parts = id.split(":")
                const clipId = parseInt(parts[1]), index = parseInt(parts[2])
                const clip = timeline.clip(clipId)
                const fx = clip && clip.effects ? clip.effects.find(e => e.index === index) : null
                if (fx)
                    prompt.ask(qsTr("Rename Effect"), fx.instanceName || fx.name || "", (text) => {
                        timeline.setString(clipId, index, "instanceName", text.trim())
                    })
                return
            }
            if (id === "internal.transitionDuration" && Ui.selectedTransition) {
                const t = Ui.selectedTransition
                const clip = timeline.clip(t.clipId)
                prompt.ask(qsTr("Set Transition Duration"), timeline.timecode(t.head ? clip.transIn : clip.transOut), (text) => {
                    const frames = timeline.parseTimecode(text, -1)
                    if (frames > 0)
                        timeline.setClipTransition(t.clipId, t.head, frames, t.head ? clip.transInType : clip.transOutType)
                })
                return
            }
            if (id === "internal.sequenceFromClip") {
                const info = mediaPool.get(Ui.selectedMedia)
                timeline.newSequence(info.name, info.mediaWidth || 1920, info.mediaHeight || 1080, Math.round((info.fps || 30) * 1000), 1000)
                timeline.placeMedia(Ui.selectedMedia, 0)
                return
            }
            if (id.startsWith("internal.attachProxy:")) {
                win.pendingProxyFor = id.substring("internal.attachProxy:".length)
                win.openFiles("attachProxy", qsTr("Attach Proxy"), false, qsTr("Video"), win.mediaPatterns)
                return
            }
            if (id.startsWith("internal.openPath:")) {
                const path = id.substring("internal.openPath:".length)
                win.guardUnsaved(() => win.openPath(path))
                return
            }
            if (id.startsWith("internal.makeSubclip:")) {
                const path = id.substring("internal.makeSubclip:".length)
                const media = mediaPool.get(path)
                prompt.ask(qsTr("Make Subclip"), media.name + qsTr(".Subclip"),
                           (text) => mediaPool.makeSubclip(path, text, media.inUs, media.outUs, Ui.projectBin))
                return
            }
            if (id.startsWith("internal.renameSubmix:")) {
                const index = parseInt(id.split(":")[1])
                const submix = timeline.submixes[index]
                prompt.ask(qsTr("Rename Submix"), submix ? submix.name : "", (text) => timeline.setTrackFlag(1000 + index, "name", text))
                return
            }
            if (id.startsWith("internal.renameTrack:")) {
                const index = parseInt(id.split(":")[1])
                const track = timeline.tracks.find(t => t.index === index)
                prompt.ask(qsTr("Rename Track"), track ? track.label : "", (text) => timeline.setTrackFlag(index, "name", text))
                return
            }
            const c = byId[id]
            if (c && (!c.enabled || c.enabled()))
                c.run()
        }
        Component.onCompleted: {
            keymap.defineAll(list.map(c => ({ id: c.id, label: c.label, category: c.category, keys: c.keys })))
            Ui.registry = commands
        }
    }

    // Live shortcuts. Keyed by command and key, so a keymap change only
    // creates or removes the Shortcuts that changed instead of all ~700.
    // Dialogs own the keyboard while they're open, and an open menu takes
    // its arrows, Enter and Escape, as a native one does: one shared gate,
    // so each Shortcut depends on a single property rather than four.
    readonly property bool shortcutsLive: !win.modalOpen && Ui.openMenus === 0 && !Ui.colorLatched
    // Home and Import cover the editor: only project, file and app keys
    // work there, so Delete or Space can't edit or play a hidden sequence.
    readonly property bool overlayShown: showHome || importMode
    readonly property bool editorShortcutsLive: shortcutsLive && !overlayShown
    // Leaving Home or Import gives the keyboard back to what had it before
    // (the covered layout was disabled, which took focus from it), or to
    // the active panel if that went. Nothing had it (as at launch): nothing.
    property Item focusBeforeOverlay: null
    property bool overlayEntered: false
    onOverlayShownChanged: {
        if (overlayShown) {
            if (!overlayEntered)
                focusBeforeOverlay = activeFocusItem && activeFocusItem.parent && activeFocusItem !== contentItem ? activeFocusItem : null
            overlayEntered = true
            return
        }
        Qt.callLater(() => {
            if (win.overlayShown || !win.overlayEntered)
                return
            win.overlayEntered = false
            const back = win.focusBeforeOverlay
            win.focusBeforeOverlay = null
            // Only when nothing has it now: the window's root, or its content.
            const now = win.activeFocusItem
            if (!back || (now && now.parent && now !== win.contentItem))
                return
            const panel = back.visible ? back : Ui.activePanel === "timeline" ? win.timelinePanel : Ui.panelItems[Ui.activePanel]
            if (panel && panel.visible)
                panel.forceActiveFocus()
        })
    }
    function worksOnOverlay(id) {
        return /^(file\.(newProject|open|openInNewTab|newProjectTab|openReadOnly|closeProject|closeAll|save|saveAs|saveCopy|saveAll|import|importFolder|importSequence|export|quit)|help\..*|edit\.(preferences|keyboard)|window\.fullScreen)$/.test(id)
    }
    // While a text input has keyboard focus, editing/timeline shortcuts
    // (Ctrl+A, Ctrl+C/X/V/Z, Delete, Backspace, Space, J/K/L/M/I/O, etc.)
    // belong exclusively to the text field (#78).
    readonly property bool textInputFocused: win.activeFocusItem !== null
                                             && (win.activeFocusItem instanceof TextInput || win.activeFocusItem instanceof TextEdit)
    KeyedListModel {
        id: shortcutModel
        keyProperty: "key"
        // panel.* keys belong to their panel, which matches them while it has focus.
        // Mouse buttons aren't key sequences: Keymap's filter runs those.
        values: { keymap.revision; return keymap.bindings.filter(b => !b.id.startsWith("panel.") && !/Mouse\d+$/.test(b.sequence))
                                                         .map(b => ({ key: b.id + "\n" + b.sequence, id: b.id, sequence: b.sequence })) }
    }
    Instantiator {
        model: shortcutModel
        delegate: Shortcut {
            required property var modelData
            // The Pen drawing in the Program Monitor owns Enter (end the
            // path) and Escape (drop it): two live shortcuts on one key fire
            // neither. Only those three keys read penDrawing.
            readonly property bool penKey: modelData.sequence === "Return" || modelData.sequence === "Enter" || modelData.sequence === "Escape"
            readonly property bool keepInText: win.worksInText(modelData.id, modelData.sequence)
            readonly property bool onOverlay: win.worksOnOverlay(modelData.id)
            sequence: modelData.sequence
            context: Qt.ApplicationShortcut
            enabled: (onOverlay ? win.shortcutsLive : win.editorShortcutsLive) && (!win.textInputFocused || keepInText) && (!penKey || !Ui.penDrawing)
            onActivated: win.runShortcut(modelData.id, modelData.sequence)
        }
    }
    // A mouse button bound as a shortcut (middle, back, forward, extras).
    Connections {
        target: keymap
        function onMouseShortcut(id, sequence) { win.runShortcut(id, sequence) }
    }
    Binding { target: keymap; property: "mouseShortcutsEnabled"; value: !win.modalOpen && Ui.openMenus === 0 }
    // Duplicate-frame stretches are worked out only while their markers show.
    Binding { target: timeline; property: "duplicateMarkers"; value: prefs.timelineDuplicateFrames === true }
    // Momentary tools, as Premiere's: a tool's key held (longer than a tap)
    // gives that tool only while it's down; letting go brings the last tool
    // back. A tap switches for good.
    property var momentaryTool: null // { previous, key, at }
    // The last shortcut that fired, for scripted checks that a key reaches
    // its command (tests/ui/shortcut-sweep.json).
    property string lastShortcut
    // Window > Voice Editor: the project's Voice sequence (made the first
    // time: three tall audio tracks, at the active sequence's frame
    // rate), opened with the first track armed.
    function openVoiceSequence() {
        let seq = timeline.sequences.find(s => String(s.name).startsWith(qsTr("Voice")))
        if (!seq) {
            const fpsNum = Math.round((timeline.fps || 30) * 1000)
            const id = timeline.newSequence(qsTr("Voice"), 1920, 1080, fpsNum, 1000, 0, 3)
            seq = { id: id }
            timeline.openSequence(id)
            // Voice sequences keep the one video track every sequence has,
            // as small as it goes; the audio tracks are tall for waveforms.
            timeline.setTrackHeights(0, 0)
            timeline.setTrackHeights(1, 120)
        }
        timeline.openSequence(seq.id)
        Ui.activePanel = "timeline"
        const first = timeline.tracks.find(t => !t.video)
        if (first && voiceOver.armedTrack < 0)
            voiceOver.armedTrack = first.index
    }
    // With the caret in a text field, keys that type or edit text belong to
    // the field: anything without Ctrl/Alt/Meta, plus the standard editing
    // chords (select all, clipboard, undo, word moves and deletes). Other
    // chords (New Bin, Import, Save...) still reach the app.
    function worksInText(id, sequence) {
        if (id === "file.save" || id === "file.saveAs" || id === "file.quit")
            return true
        const s = String(sequence)
        if (!/(^|\+)(Ctrl|Alt|Meta)\+/.test(s))
            return false
        if (/^Ctrl\+(Shift\+)?(A|C|X|V|Z|Y|Ins|Insert)$/i.test(s))
            return false
        return !/^(Ctrl|Alt|Meta)\+(Shift\+)?(Left|Right|Up|Down|Home|End|Backspace|Del|Delete)$/i.test(s)
    }
    function runShortcut(id, sequence) {
        if (win.textInputFocused && !win.worksInText(id, sequence))
            return
        // Mouse shortcuts come here without a Shortcut's gate.
        if (win.overlayShown && !win.worksOnOverlay(id))
            return
        lastShortcut = id
        // Recording line by line: Return keeps the line and stops, Escape
        // throws it away and stops, Backspace records it again.
        if (voiceOverRecorder.runRecordingKey(sequence))
            return
        const before = Ui.tool
        Ui.runKey(id, () => commands.runKey(id))
        const single = typeof sequence === "string" && sequence.length > 0 && sequence.indexOf("+") < 0
        if (id.startsWith("tool.") && single && Ui.tool !== before)
            momentaryTool = { previous: before, key: sequence.toUpperCase(), at: Date.now() }
    }
    Connections {
        target: typeof keyWatch !== "undefined" ? keyWatch : null
        function onReleased(key) {
            const m = win.momentaryTool
            if (!m || key.toUpperCase() !== m.key)
                return
            win.momentaryTool = null
            if (Date.now() - m.at > 250)
                Ui.tool = m.previous
        }
    }

    // A timeline clip in the Source Monitor as Premiere opens it: its media
    // with the clip's In and Out marked and the frame under the playhead
    // (or its first) showing.
    function openClipInSource(id) {
        const c = timeline.clip(id)
        if (!c || !c.path)
            return
        const linked = session.openLinkedSource(id)
        if (!linked) session.loadSource(c.path)
        if (c.kind === "media" && c.sourceUs >= 0) {
            const span = Math.max(1, Math.round(c.length * (c.speed || 1)))
            const first = Math.round(c.inPoint)
            if (!linked)
                session.setSourceRangeFrames(first, first + span)
            const into = program.position >= c.start && program.position < c.start + c.length ? Math.round((program.position - c.start) * (c.speed || 1)) : 0
            source.seek(first + into)
        }
        Ui.activeMonitor = "source"
        Ui.showSourceTab()
    }
    // The edit point nearest the playhead, picked as `mode` on its incoming
    // clip's head (`head`) or outgoing clip's tail; the playhead goes to it.
    function pickNearestEdit(head, mode) {
        const p = timeline.editPointAt(program.position)
        if (p.frame === undefined)
            return false
        const clipId = mode === "roll" ? (p.incoming || p.outgoing) : head ? p.incoming : p.outgoing
        if (!clipId)
            return false
        Ui.selectedEdits = [{ clipId: clipId, head: mode === "roll" ? p.incoming !== 0 : head, mode: mode }]
        program.seek(p.frame)
        Ui.activePanel = "timeline"
        return true
    }

    // ---- Wiring -----------------------------------------------------------------

    Connections { target: mediaPool; function onMessage(text) { toast.show(text) } }
    // Long-GOP files (keyframes more than 2 s apart: phone footage, some
    // screen recorders): every click on the timeline decodes seconds of
    // frames to land. Offer proxies, once per import. The same offer on a
    // small machine for media it won't play smoothly (H.265, AV1, 10-bit,
    // above 1080p). Scripted runs ask only when a test turns it on.
    property bool proxyPromptInScripts: false
    property var longGopArrivals: []
    Connections {
        target: mediaPool
        function onImported(paths) {
            if (prefs.mediaProxyPrompt === false || (scripted && !win.proxyPromptInScripts))
                return
            // Worth it only where a jump decodes a lot: a long GOP of big
            // frames in a file long enough to scrub (not a GIF clip from KLIPY).
            const cost = Number(prefs.mediaProxyPromptCost) || 150
            const longEnough = Number(prefs.mediaProxyPromptSeconds) || 15
            const slow = paths.filter(p => ((mediaPool.keyframeGap(p) > 2 && mediaPool.seekCost(p) >= cost) || mediaPool.heavyForMachine(p))
                                           && mediaPool.durationSeconds(p) >= longEnough && proxies.status(p) === "none")
            if (slow.length === 0)
                return
            win.longGopArrivals = win.longGopArrivals.concat(slow.filter(p => win.longGopArrivals.indexOf(p) < 0))
            longGopTimer.restart()
        }
    }
    // On battery a laptop's GPU and CPU are held back: Auto and Full
    // playback go to half resolution until it is plugged in again.
    Timer {
        id: batteryTimer
        property bool saving: false
        property int before: 0
        interval: 30000
        repeat: true
        running: prefs.playbackBatterySaver === true && !scripted
        function check() {
            if (!running)
                return
            const battery = prefs.onBattery()
            if (battery && !saving && program.resolution < 2) {
                before = program.resolution
                program.resolution = 2
                saving = true
                toast.show(qsTr("On battery: playback at half resolution"))
            } else if (!battery && saving) {
                if (program.resolution === 2)
                    program.resolution = before
                saving = false
            }
        }
        onTriggered: check()
    }
    Timer {
        id: longGopTimer
        interval: 600 // one question for a batch of files arriving one by one
        onTriggered: {
            const files = win.longGopArrivals
            win.longGopArrivals = []
            if (files.length === 0)
                return
            const gap = Math.max(...files.map(p => mediaPool.keyframeGap(p)))
            const name = files.length === 1 ? files[0].split("/").pop() : qsTr("%n file(s)", "", files.length)
            confirm.ask(qsTr("Create proxies for smoother editing?"),
                        (gap > 2 ? qsTr("%1 has keyframes up to %2 s apart, so every jump on the timeline decodes seconds of video before it shows.")
                                       .arg(name).arg(gap.toFixed(1))
                                 : qsTr("%1 is heavy for this computer to play: H.265, AV1, 10-bit or larger than 1080p.").arg(name))
                            + " " + qsTr("Proxies are light copies used while you edit; exports still read the originals."),
                        qsTr("Create Proxies"), () => { proxies.create(files); program.useProxies = true },
                        qsTr("Don't Ask Again"), () => prefs.set("mediaProxyPrompt", false))
        }
    }
    // Project Read-Only stops timeline edits too.
    Binding { target: timeline; property: "readOnly"; value: projectPanel.readOnly }
    // Find Faces selects what it found in the Project panel.
    Connections {
        target: mediaPool
        function onFacesFound(paths, searched) {
            if (paths.length === 0)
                return
            Ui.showPanel("project")
            projectPanel.setSelection(paths)
        }
    }
    Connections { target: timeline; function onMessage(text) { toast.show(text) } }
    // AI model downloads (Preferences, the Object Mask bar, Remove Background).
    Connections {
        target: aiModels
        function onFailed(id, error) { toast.show(error) }
        function onInstalled(id) {
            const m = aiModels.models.find(x => x.id === id)
            if (m)
                toast.show(qsTr("%1 is ready.").arg(m.name))
        }
    }
    Connections { target: project; function onMessage(text) { toast.show(text) } }
    // Premiere's Fewer Audio Channels dialog: the new file lacks channels
    // that clips use; remove those clips, keep them disabled, or skip.
    // Queued so batch folder relinks (#99) never drop a second warning.
    property var channelWarningQueue: []
    function showNextChannelWarning() {
        if (confirm.visible || channelWarningQueue.length === 0)
            return
        const w = channelWarningQueue[0]
        channelWarningQueue = channelWarningQueue.slice(1)
        const next = () => Qt.callLater(win.showNextChannelWarning)
        confirm.ask(qsTr("Fewer Audio Channels"),
                    qsTr("%1 has %2 audio channels; %3 had %4. %n audio clip(s) use channels the new file doesn't have.", "", w.orphaned)
                        .arg(w.to.split("/").pop()).arg(w.has).arg(w.from.split("/").pop()).arg(w.had),
                    qsTr("Remove Those Clips"), () => { project.relinkFileLater(w.from, w.to, "remove"); next() },
                    qsTr("Disable Them"), () => { project.relinkFileLater(w.from, w.to, "disable"); next() })
    }
    Connections {
        target: project
        function onFewerAudioChannels(from, to, had, has, orphaned) {
            win.channelWarningQueue = win.channelWarningQueue.concat([{ from: from, to: to, had: had, has: has, orphaned: orphaned }])
            win.showNextChannelWarning()
        }
    }
    // General > Show Project Load Error dialog.
    Connections {
        target: project
        function onLoadProblems(heading, details, offline) {
            if (!prefs.generalLoadErrors)
                return
            const list = details.slice(0, 8).join("\n") + (details.length > 8 ? "\n" + qsTr("…and %n more", "", details.length - 8) : "")
            confirm.ask(qsTr("Project Load Error"), heading + "\n\n" + list, offline ? qsTr("Link Media…") : qsTr("OK"),
                        offline ? () => commands.run("file.linkMedia") : null)
        }
    }
    Connections { target: session; function onMessage(text) { toast.show(text) } }
    Connections { target: proxies; function onMessage(text) { toast.show(text) } }
    Connections { target: library; function onMessage(text) { toast.show(text) } }
    Connections { target: previews; function onMessage(text) { toast.show(text) } }
    Connections { target: voiceOver; function onMessage(text) { toast.show(text) } }
    Connections { target: mediaJobs; function onMessage(text) { toast.show(text) } }
    Connections { target: clipOps; function onMessage(text) { toast.show(text) } }
    Connections {
        target: clipOps
        function onAudioProcessed(name, changed) {
            toast.show(changed > 0 ? qsTr("%1: %2 clip(s) processed.").arg(name).arg(changed)
                       : changed < 0 ? qsTr("%1 cancelled.").arg(name) : qsTr("%1 changed nothing.").arg(name))
        }
    }
    Connections { target: clipOps; function onAudioMarked(name, added) { if (added > 0) toast.show(qsTr("%1: %2 marker(s) added.").arg(name).arg(added)) } }
    Connections { target: program; function onPlayingChanged() { if (!program.playing && voiceOver.recording) voiceOver.stop() } }
    function followSelection() {
        // A press already owns the selection before it crosses the drag threshold.
        if (Ui.openMenus > 0 || timelinePanel.dragMode !== "" || timelinePanel.dragIds.length)
            return
        if (timeline.followPlayhead(program.position)) {
            Ui.selectedGap = null
        } else {
            const gap = timeline.gapAtPlayhead(program.position)
            Ui.selectedGap = gap.start !== undefined ? timelinePanel.makeGap(gap.track, gap, false) : null
        }
    }
    Connections {
        target: program
        enabled: Ui.selectionFollowsPlayhead
        function onPositionChanged() { win.followSelection() }
    }
    // Select All where the work is, as in Premiere: every keyframe of the
    // clip Effect Controls shows; on the timeline, with keyframes of a
    // clip's band picked, every keyframe of those bands; else every clip.
    function selectAllHere() {
        // Project: every row it shows (search results, open bins).
        const bin = win.activeBin()
        if (bin) {
            bin.setSelection(bin.rows.map(r => r.item.path))
            return
        }
        if (Ui.activePanel === "effectControls") {
            const ids = [effectControlsPanel.videoId, effectControlsPanel.audioId].filter((id, i, all) => id > 0 && all.indexOf(id) === i)
            if (ids.length > 0) {
                let keys = []
                for (const id of ids)
                    keys = keys.concat(effectControlsPanel.allKeyEntries(id))
                Ui.selectedKeys = keys
                return
            }
        }
        const picked = Ui.selectedKeys.filter(k => k.band)
        if (Ui.activePanel === "timeline" && picked.length > 0) {
            const keys = [], seen = {}
            for (const k of picked) {
                const band = k.clipId + ":" + k.index + ":" + k.key
                if (seen[band])
                    continue
                seen[band] = true
                const fx = (timeline.clip(k.clipId).effects || []).find(e => e.index === k.index)
                const param = fx ? (fx.params || []).find(p => p.key === k.key) : null
                const all = param && param.keys ? param.keys : []
                if (all.length === 0)
                    keys.push(...picked.filter(o => o.clipId === k.clipId && o.index === k.index && o.key === k.key))
                for (const one of all)
                    keys.push({ clipId: k.clipId, index: k.index, key: k.key, frame: one.frame, band: true })
            }
            Ui.selectedKeys = keys
            return
        }
        timeline.selectAll()
    }
    property var maskToolSelection: []
    function noteMaskToolSelection() {
        maskToolSelection = Ui.isClipMaskTool(Ui.tool) ? timeline.selection.slice() : []
    }
    function cleanupMaskState() {
        let maskClipGone = false
        if (Ui.maskClip > 0) {
            const info = timeline.clipColorInfo(Ui.maskClip)
            if (!info || !info.clipId) {
                Ui.pickMask(0, -1)
                maskClipGone = true
            } else if (Ui.maskEffect >= 0) {
                const clip = timeline.clip(Ui.maskClip)
                if (!clip || !(clip.effects || []).some(e => e.index === Ui.maskEffect))
                    Ui.pickMask(0, -1)
            }
        }
        if (Ui.maskDrawClip > 0) {
            const info = timeline.clipColorInfo(Ui.maskDrawClip)
            if (!info || !info.clipId)
                Ui.maskDrawClip = 0
        }
        if (Ui.isClipMaskTool(Ui.tool) && (maskClipGone || (maskToolSelection.length > 0 && timeline.selection.length === 0
                                                            && maskToolSelection.some(id => !timeline.clipColorInfo(id).clipId))))
            Ui.tool = "select"
        noteMaskToolSelection()
    }
    Connections {
        target: timeline
        function onSelectionChanged() {
            if (Ui.selectedKeys.length > 0) Ui.selectedKeys = []
            if (timeline.selection.length > 0 && Ui.openMenus === 0) Ui.selectedGap = null
            if (Ui.isClipMaskTool(Ui.tool) && win.maskToolSelection.length > 0 && timeline.selection.length === 0
                    && win.maskToolSelection.some(id => !timeline.clipColorInfo(id).clipId))
                Ui.tool = "select"
            win.noteMaskToolSelection()
        }
        function onStateChanged() {
            if (Ui.openMenus === 0) Ui.selectedGap = null
            win.cleanupMaskState()
        }
        function onModelReset() { win.cleanupMaskState() }
    }
    Connections { target: program; function onAudioErrorChanged() { if (program.audioError) toast.show(program.audioError) } }
    Connections {
        target: exporter
        function onFinished(ok, path, message) { toast.show(message) }
        // The queue's end action (Export dialog > When the Queue Is Done).
        function onRevealRequested(folder) { Qt.openUrlExternally("file://" + folder) }
        function onAfterQueueDone(message) { toast.show(message) }
    }
    Connections {
        target: Ui
        function onToolChanged() { win.noteMaskToolSelection() }
        function onToast(text) { toast.show(text) }
        function onSourceTabRequested() { Ui.showPanel("source") }
        function onEffectControlsRequested() { Ui.showPanel("effectControls") }
        function onLeaderEditRequested(id) { win.dlg(newItemLoader).editLeader(id) }
    }

    function continueQuit() {
        win.quitting = false
        Qt.callLater(() => win.close())
    }
    onClosing: (close) => {
        if (win.discardOnClose)
            return
        const pending = project.openProjects.find(tab => tab.dirty)
        if (!pending && !project.dirty)
            return
        close.accepted = false
        if (win.quitting)
            return
        if (!project.dirty)
            program.seek(project.switchProjectTab(pending.index, program.position))
        confirm.ask(qsTr("Save changes to %1?").arg(project.title), qsTr("Your edits will be lost if you quit without saving."),
                    qsTr("Save"), () => {
                        if (project.path === "") {
                            win.quitting = true
                            win.saveProject(true, true)
                        } else if (win.saveProject(false, true)) {
                            win.continueQuit()
                        }
                    },
                    qsTr("Don't Save"), () => {
                        if (project.openProjects.some(tab => !tab.active && tab.dirty)) {
                            project.closeProjectTab(project.activeProjectTab, true)
                            win.continueQuit()
                        } else {
                            win.discardOnClose = true
                            win.close()
                        }
                    })
    }
    function offerRecovery() {
        if (project.recoveryAvailable)
            confirm.ask(qsTr("Recover unsaved work?"), qsTr("A1Edit closed unexpectedly. An autosave from %1 is available.").arg(project.recoveryTime),
                        qsTr("Recover"), () => project.restoreRecoveryLater(),
                        qsTr("Discard"), () => project.discardRecovery())
    }
    Connections {
        target: project
        function onRecoveryChanged() {
            if (project.recoveryAvailable)
                Qt.callLater(win.offerRecovery)
        }
    }
    Timer {
        running: startupCommands.length > 0
        interval: 800
        onTriggered: { for (const id of startupCommands) commands.run(id.trim()) }
    }
    property bool applyingSizes: false
    // Global Mute: the playback volume goes to both monitors; Mute silences
    // all of them or only the Source or Program Monitor, leaving clip and
    // track mutes, the mix, the meters and exports as they are.
    function applyMute() {
        program.setMonitorVolume(prefs.playbackMonitorVolume)
        const on = prefs.playbackMonitorMute, scope = prefs.playbackMuteScope
        program.muted = on && scope !== "source"
        source.muted = on && scope !== "program"
    }
    function setGlobalMute(scope) {
        if (prefs.playbackMonitorMute && prefs.playbackMuteScope === scope) {
            prefs.set("playbackMonitorMute", false)
            return
        }
        prefs.set("playbackMuteScope", scope)
        prefs.set("playbackMonitorMute", true)
    }
    // Shortcut glyphs the menu font lacks (↵, ⌫, arrows) send the text
    // engine through the system's fonts for a fallback the first time one
    // is laid out: 2.5 ms for ↵ alone, inside the first opening of a menu
    // that shows it. Laid out once while idle, a few glyphs per step; the
    // fallback fonts found stay with the menu font for the session.
    function warmMenuGlyphs() {
        const seen = new Set()
        for (const b of keymap.bindings)
            for (const ch of keymap.shortcutText(b.id))
                if (ch.charCodeAt(0) > 127)
                    seen.add(ch)
        const glyphs = Array.from(seen)
        for (let i = 0; i < glyphs.length; i += 4) {
            const part = glyphs.slice(i, i + 4).join("")
            Ui.whenIdle(() => {
                glyphMetrics.font = appMenuBar.menuAt(0).font
                glyphMetrics.text = part
                return glyphMetrics.advanceWidth
            })
        }
    }
    TextMetrics { id: glyphMetrics }
    // The menu bar's menus and submenus build their rows while idle, one
    // menu a step: building them (7-12 ms a menu) was most of a menu's
    // first opening.
    function warmMenus() {
        const all = []
        const add = (m) => {
            all.push(m)
            for (let i = 0; i < m.count; ++i) {
                const row = m.itemAt(i)
                if (row && row.subMenu)
                    add(row.subMenu)
            }
        }
        for (const m of appMenuBar.menus)
            add(m)
        for (const m of all)
            Ui.whenIdle(() => { if (m.measured === false) m.measured = true })
    }
    Component.onCompleted: {
        // The GPU failed last time and the interface draws in software now:
        // say so once, and where to try the GPU again.
        if (typeof gpuRestartNote !== "undefined" && gpuRestartNote !== "")
            Qt.callLater(() => toast.show(gpuRestartNote + " " + qsTr("Preferences > Graphics can try the GPU again.")))
        if (typeof gpuFallbackReason !== "undefined" && gpuFallbackReason !== "")
            Qt.callLater(() => toast.show(qsTr("Drawing without the GPU, which failed at the last start (%1). Preferences > Graphics can try it again.").arg(gpuFallbackReason)))
        Ui.dragProxy = dragProxy
        Ui.voiceOverRecorder = voiceOverRecorder
        Ui.voiceOverSettings = voiceOverSettings
        Ui.transitionDialog = transitionDialog
        win.applyMute()
        Ui.restoreWorkspaces()
        Qt.callLater(applySizes)
        Ui.whenIdle(warmMenuGlyphs)
        // The Effects panel's list (and the Audio Effects menu's folders made
        // from it), before the menus build their rows.
        Ui.whenIdle(() => { effectsPanel.catalogWanted = true })
        Ui.whenIdle(() => { win.audioFxWanted = true })
        Ui.whenIdle(warmMenus)
        program.resolution = prefs.playbackResolution
        batteryTimer.check()
        program.loop = prefs.playbackLoop
        if (project.recoveryAvailable)
            win.offerRecovery()
        else if (prefs.generalStartup === "recent" && prefs.recentProjects.length > 0 && !startedWithFile)
            win.openPath(prefs.recentProjects[0])
        // General > Show system compatibility issues: what this machine
        // lacks, once at startup.
        // Checked on a worker (the GPU memory read can run nvidia-smi).
        if (prefs.generalCompatibilityCheck && !scripted && !project.recoveryAvailable)
            prefs.checkCompatibility(false)
        // Once per machine: how fast it decodes HD, timed (#115).
        if (!scripted)
            prefs.benchMachineLater()
        // A video plug-in that crashed the last session is switched off.
        const crashedPlugin = timeline.videoPluginCrash()
        if (crashedPlugin !== "")
            toast.show(qsTr("The plug-in %1 closed A1Edit last time, so it's switched off. Preferences > Graphics > Video Plug-in Manager turns it back on.").arg(crashedPlugin))
    }

    // ---- Menu bar -------------------------------------------------------------------

    // The menu bar's menus (and their submenus) stay below the bar: a long
    // one moved up over it hid the other titles, so hovering them didn't
    // switch menus.
    component AppMenu: PMenu {
        id: appMenu
        topMargin: Math.max(6, barRow.height)
        // Hovering another title opens its menu while this one still fades
        // out; done fading, this one handed the keyboard to the window.
        // The open menu takes it back (Escape, arrows and search).
        onClosed: {
            if (appMenu.isSubmenu)
                return
            const open = appMenuBar.menus.find(m => m !== appMenu && m.opened)
            if (open)
                open.forceActiveFocus()
        }
    }
    component Cmd: PMenuItem {}

    // On macOS the menus are in the system's menu bar, which left this row
    // holding the mode tabs and a few buttons beside 600 px of nothing.
    // There they move into the header of the top right panel group (or the
    // maximized one) and the row gives its height back; it returns while no
    // such header is on show (Home, Import mode, a stacked group).
    readonly property bool nativeMenus: Qt.platform.pluginName === "cocoa"
    readonly property Item toolsHost: {
        if (!nativeMenus || showHome)
            return null
        if (maxFrame.visible)
            return maxFrame.stacked ? null : maxFrame
        // The rightmost group along the top with room for the buttons; a
        // narrow one (Effect Controls docked there at a quarter of the
        // window) passes them to the group on its left. With none that
        // wide, the widest takes them rather than the row coming back.
        const top = [frameC, frameB, frameA].filter(f => f.visible && !f.stacked)
        if (top.length === 0)
            return null
        return top.find(f => f.width >= 300) || top.reduce((a, b) => b.width > a.width ? b : a)
    }
    // In a narrow header only the buttons used all the time stay.
    readonly property bool toolsRoomy: !toolsHost || toolsHost.width >= 520
    Binding {
        target: win.toolsHost
        property: "headerExtraWidth"
        value: (modeTabs.visible ? modeTabs.width + 12 : 0) + appTools.width
        when: win.toolsHost !== null
        restoreMode: Binding.RestoreBindingOrValue
    }
    // What is running in the background, for the status bar or, without
    // one, beside the buttons.
    readonly property string busyText: project.opening ? (project.openTotal > 0 ? qsTr("Opening project: %1 of %2 media").arg(project.openDone).arg(project.openTotal) : qsTr("Opening project…"))
        : exporter.running ? qsTr("Exporting %1%").arg(Math.round(exporter.progress * 100))
        : voiceOver.recording ? (voiceOverRecorder.lines > 0 ? qsTr("● Recording voice-over, line %1").arg(voiceOverRecorder.lines + 1) : qsTr("● Recording voice-over"))
        : previews.busy ? qsTr("Rendering previews %1%").arg(Math.round(previews.progress * 100))
        : proxies.busy ? qsTr("Building proxies %1%").arg(Math.round(proxies.progress * 100))
        : mediaPool.pending > 0 ? qsTr("Importing…") : ""
    menuBar: Rectangle {
        id: barRow
        implicitHeight: win.toolsHost ? 0 : 26
        color: Style.header
        Rectangle { visible: !win.toolsHost; anchors.bottom: parent.bottom; width: parent.width; height: 1; color: Style.border }
        MenuBar {
        id: appMenuBar
        anchors.left: parent.left
        anchors.top: parent.top
        width: implicitWidth
        font.family: Style.font
        font.pixelSize: Style.body
        background: Rectangle { color: Style.header; implicitHeight: 26 }
        delegate: MenuBarItem {
            id: barItem
            implicitHeight: 26
            contentItem: Text {
                text: barItem.text.replace("&", "")
                color: barItem.highlighted ? Style.strong : Style.text
                font: barItem.font
                verticalAlignment: Text.AlignVCenter
                horizontalAlignment: Text.AlignHCenter
            }
            // As the macOS menu bar: a rounded highlight inset in the bar.
            background: Rectangle {
                anchors { fill: parent; topMargin: 3; bottomMargin: 3 }
                radius: 5
                color: barItem.highlighted ? (Style.light ? Qt.rgba(0, 0, 0, 0.1) : Qt.rgba(1, 1, 1, 0.14)) : "transparent"
            }
        }
        AppMenu {
            title: qsTr("&File")
            Cmd { command: "file.newProject" }
            Cmd { command: "file.newProduction" }
            Cmd { command: "file.newSequence" }
            AppMenu {
                title: qsTr("New Sequence from Template")
                Cmd { command: "template.newYoutubeTutorial" }
                Cmd { command: "template.newShort" }
                Cmd { command: "template.newPodcastClip" }
            }
            Cmd { command: "project.newBin" }
            Cmd { command: "file.newBinFromSelection" }
            Cmd { command: "project.newSearchBin" }
            Cmd { command: "new.projectShortcut" }
            AppMenu {
                title: qsTr("New Item")
                Cmd { command: "graphics.newTitle" }
                Cmd { command: "new.adjustment" }
                Cmd { command: "new.bars" }
                Cmd { command: "new.hdBars" }
                Cmd { command: "new.generateAudio" }
                Cmd { command: "new.offlineFile" }
            Cmd { command: "new.leader" }
                Cmd { command: "new.blackVideo" }
                Cmd { command: "new.colorMatte" }
                Cmd { command: "new.transparent" }
                Cmd { command: "new.photoshop" }
                Cmd { command: "new.captions" }
            }
            Cmd { command: "file.open" }
            Cmd { command: "file.openInNewTab" }
            Cmd { command: "file.newProjectTab" }
            Cmd { command: "file.openReadOnly" }
            Cmd { command: "file.openProduction" }
            Cmd { command: "file.convertToProduction" }
            Cmd { command: "file.closeProduction" }
            AppMenu {
                title: qsTr("Team Project")
                Cmd { command: "team.share" }
                Cmd { command: "team.join" }
                PMenuSeparator {}
                Cmd { command: "team.shareChanges" }
                Cmd { command: "team.getLatest" }
                PMenuSeparator {}
                Cmd { command: "team.lockSequence" }
                Cmd { command: "team.unlockSequence" }
                Cmd { command: "team.leave" }
                PMenuSeparator {}
                Cmd { command: "library.addSelection" }
            }
            AppMenu {
                title: qsTr("Open Recent")
                Repeater {
                    model: prefs.recentProjects
                    PMenuItem { required property string modelData; text: modelData.split("/").pop(); onTriggered: win.guardUnsaved(() => win.openPath(modelData)) }
                }
            }
            Cmd { command: "file.close" }
            Cmd { command: "file.closeProject" }
            Cmd { command: "file.closeAll" }
            PMenuSeparator {}
            Cmd { command: "file.save" }
            Cmd { command: "file.saveAs" }
            Cmd { command: "file.saveCopy" }
            Cmd { command: "file.saveAll" }
            Cmd { command: "file.revert" }
            PMenuSeparator {}
            Cmd { command: "file.import" }
            Cmd { command: "file.searchGifs" }
            AppMenu {
                title: qsTr("Import Recent File")
                enabled: (prefs.recentImports || []).length > 0
                Repeater {
                    model: prefs.recentImports
                    PMenuItem {
                        required property string modelData
                        text: modelData.split("/").pop()
                        onTriggered: { mediaPool.importFiles([modelData], Ui.projectBin); win.rememberImports([modelData]) }
                    }
                }
            }
            Cmd { command: "file.importFolder" }
            Cmd { command: "file.importSequence" }
            Cmd { command: "file.importFromBrowser" }
            Cmd { command: "file.recordScreen" }
            Cmd { command: "file.importEdlXml" }
            Cmd { command: "effects.importPremiere" }
            Cmd { command: "effects.exportPresets" }
            PMenuSeparator {}
            Cmd { command: "file.linkMedia" }
            Cmd { command: "file.editOffline" }
            Cmd { command: "file.projectManager" }
            AppMenu {
                title: qsTr("Project Settings")
                Repeater {
                    model: [qsTr("General…"), qsTr("Color…"), qsTr("Scratch Disks…"), qsTr("Ingest Settings…")]
                    PMenuItem { required property string modelData; required property int index; text: modelData; onTriggered: win.dlg(projectSettingsLoader).open(index) }
                }
            }
            AppMenu {
                title: qsTr("Get Properties for")
                Cmd { command: "file.propertiesFile"; text: qsTr("File…") }
                Cmd { command: "file.propertiesSelection"; text: qsTr("Selection") }
            }
            AppMenu {
                title: qsTr("Export")
                Cmd { command: "file.export" }
                Cmd { command: "file.sendToEncoder" }
                Cmd { command: "file.quickExport" }
                Cmd { command: "file.watchFolders" }
                Cmd { command: "file.exportFrame" }
                PMenuSeparator {}
                Cmd { command: "captions.export"; text: qsTr("Captions…") }
                Cmd { command: "file.exportMarkers" }
                Cmd { command: "file.exportEdl" }
                Cmd { command: "file.exportXml" }
                Cmd { command: "file.exportAaf" }
                Cmd { command: "file.exportAle" }
            }
            PMenuSeparator {}
            Cmd { command: "file.quit" }
        }
        AppMenu {
            title: qsTr("&Edit")
            Cmd { command: "edit.undo"; text: timeline.undoText ? qsTr("Undo %1").arg(timeline.undoText) : qsTr("Undo") }
            Cmd { command: "edit.redo"; text: timeline.redoText ? qsTr("Redo %1").arg(timeline.redoText) : qsTr("Redo") }
            Cmd { command: "edit.undoSelection" }
            Cmd { command: "edit.redoSelection" }
            PMenuSeparator {}
            Cmd { command: "edit.cut" }
            Cmd { command: "edit.copy" }
            Cmd { command: "edit.paste" }
            Cmd { command: "edit.pasteInsert" }
            Cmd { command: "edit.pasteAttributes" }
            Cmd { command: "edit.pasteMask" }
            Cmd { command: "edit.removeAttributes" }
            Cmd { command: "edit.clear" }
            Cmd { command: "edit.rippleDelete" }
            Cmd { command: "edit.duplicate" }
            Cmd { command: "edit.selectAll" }
            Cmd { command: "edit.selectMatching" }
            Cmd { command: "select.allVideo" }
            Cmd { command: "select.allAudio" }
            Cmd { command: "select.allTransitions" }
            Cmd { command: "edit.deselectAll" }
            PMenuSeparator {}
            Cmd { command: "edit.find" }
            Cmd { command: "edit.findFaces" }
            AppMenu {
                title: qsTr("Label")
                Cmd { command: "edit.selectLabelGroup" }
                PMenuSeparator {}
                Repeater {
                    model: Style.labels
                    PMenuItem {
                        required property var modelData
                        required property int index
                        text: modelData.name
                        onTriggered: {
                            if (Ui.activePanel === "project" && Ui.projectSelection.length > 0)
                                mediaPool.setLabel(Ui.projectSelection, index)
                            else
                                timeline.setClipValue(timeline.selection, "label", index)
                        }
                    }
                }
            }
            Cmd { command: "edit.removeUnused" }
            Cmd { command: "edit.consolidateDuplicates" }
            Cmd { command: "edit.editOriginal" }
            PMenuSeparator {}
            Cmd { command: "edit.keyboard" }
            AppMenu {
                title: qsTr("Preferences")
                Repeater {
                    model: [qsTr("General…"), qsTr("Appearance…"), qsTr("Audio…"), qsTr("Audio Hardware…"), qsTr("Auto Save…"),
                            qsTr("Color…"), qsTr("Graphics…"), qsTr("Labels…"), qsTr("Media…"), qsTr("Media Analysis & Transcription…"),
                            qsTr("Media Cache…"), qsTr("Memory…"), qsTr("Playback…"), qsTr("Timeline…"), qsTr("Trim…")]
                    PMenuItem { required property string modelData; required property int index; text: modelData; onTriggered: win.dlg(preferencesLoader).open(index) }
                }
            }
            Cmd { command: "edit.reset" }
        }
        AppMenu {
            id: clipMenu // its checkmarks read the selection only while it's open
            title: qsTr("&Clip")
            // Audio Effects' folders come from the Effects panel's list,
            // built on first use; before the rows, so the search finds them.
            onAboutToShow: { effectsPanel.catalogWanted = true; win.audioFxWanted = true }
            Cmd { command: "clip.rename" }
            Cmd { command: "clip.makeSubclip" }
            Cmd { command: "clip.editSubclip" }
            Cmd { command: "file.editOffline" }
            Cmd { command: "clip.speed" }
            Cmd { command: "clip.audioGain" }
            AppMenu {
                title: qsTr("Rotate and Flip")
                Cmd { command: "clip.rotateCW" }
                Cmd { command: "clip.rotateCCW" }
                Cmd { command: "clip.flipH" }
                Cmd { command: "clip.flipV" }
            }
            AppMenu {
                title: qsTr("Ken Burns")
                Cmd { command: "clip.kenBurns.zoomIn" }
                Cmd { command: "clip.kenBurns.zoomOut" }
                Cmd { command: "clip.kenBurns.panLeft" }
                Cmd { command: "clip.kenBurns.panRight" }
                Cmd { command: "clip.kenBurns.panUp" }
                Cmd { command: "clip.kenBurns.panDown" }
            }
            AppMenu {
                title: qsTr("Audio Options")
                Cmd { command: "clip.audioGain" }
                Cmd { command: "clip.breakoutMono" }
                Cmd { command: "clip.separateCrosstalk" }
                Cmd { command: "clip.audioRenderReplace" }
                Cmd { command: "clip.extractAudio" }
                Cmd { command: "clip.bypassAudioEffects" }
                Cmd { command: "clip.autoEqSpeech" }
                Cmd { command: "clip.trimAudioToRange" }
                Cmd { command: "clip.duckUnderTopClip" }
                Cmd { command: "clip.followTopClip" }
                Cmd { command: "clip.duplicateToNewTrack" }
                Cmd { command: "clip.crossfadeTracks" }
                Cmd { command: "clip.mixAndRender" }
                AppMenu {
                    title: qsTr("Align Tracks")
                    Cmd { command: "clip.align.startToZero" }
                    Cmd { command: "clip.align.startToCursor" }
                    Cmd { command: "clip.align.endToCursor" }
                    Cmd { command: "clip.align.together" }
                    Cmd { command: "clip.align.endToEnd" }
                }
                Cmd { command: "clip.copyAudioEffectChain" }
                Cmd { command: "clip.pasteAudioEffectChain" }
            }
            Cmd { command: "clip.sceneDetect" }
            PMenuSeparator {}
            Cmd { command: "clip.insert" }
            Cmd { command: "clip.overwrite" }
            PMenuSeparator {}
            Cmd { command: "clip.replaceFootage" }
            AppMenu {
                title: qsTr("Replace With Clip")
                Cmd { command: "clip.replaceFromSource" }
                Cmd { command: "clip.replaceFromSourceMatch" }
                Cmd { command: "clip.replaceFromBin" }
            }
            Cmd { command: "clip.renderReplace" }
            Cmd { command: "clip.renderReplaceEffects" }
            Cmd { command: "clip.editInCompositor" }
            Cmd { command: "clip.editInAudioEditor" }
            // Every audio effect, process, generator and analysis by folder, as
            // Audition's Effects menu lays them out. Picking a real-time one
            // puts it on the selected clips; the others open their dialog.
            AppMenu {
                id: audioFxMenu
                objectName: "audioEffectsMenu"
                title: qsTr("Audio Effects")
                Instantiator {
                    model: win.audioFxFolders.length
                    onObjectAdded: (index, object) => audioFxMenu.insertMenu(index, object)
                    onObjectRemoved: (index, object) => audioFxMenu.removeMenu(object)
                    delegate: AppMenu {
                        id: folderMenu
                        required property int index
                        readonly property var folder: win.audioFxFolders[index] || ({ name: "", items: [] })
                        title: folder.name
                        Instantiator {
                            model: folderMenu.folder.items.length
                            onObjectAdded: (at, object) => folderMenu.insertItem(at, object)
                            onObjectRemoved: (at, object) => folderMenu.removeItem(object)
                            delegate: PMenuItem {
                                required property int index
                                readonly property var entry: folderMenu.folder.items[index] || ({ name: "" })
                                text: entry.name
                                onTriggered: effectsPanel.apply(entry)
                            }
                        }
                    }
                }
            }
            AppMenu {
                title: qsTr("Audio Processing")
                Cmd { command: "clip.processAudio" }
                Cmd { command: "clip.repeatAudioProcess" }
                Cmd { command: "clip.normalizeAudio" }
                Cmd { command: "clip.loudnessNormalize" }
                Cmd { command: "clip.reverseAudio" }
                Cmd { command: "clip.truncateSilence" }
                Cmd { command: "clip.crossfadeTracks" }
                Cmd { command: "clip.clipFix" }
                Cmd { command: "clip.applyAudioEffects" }
                PMenuSeparator {}
                Cmd { command: "clip.analyzeAudio" }
                Cmd { command: "clip.findClipping" }
                Cmd { command: "clip.findClicks" }
            }
            Cmd { command: "clip.restoreUnrendered" }
            Cmd { command: "clip.restoreCaptions" }
            PMenuSeparator {}
            Cmd { command: "clip.enable" }
            Cmd { command: "clip.link" }
            Cmd { command: "clip.unlink" }
            Cmd { command: "clip.synchronize" }
            Cmd { command: "clip.mergeClips" }
            AppMenu {
                title: qsTr("Audio Channels")
                Repeater {
                    model: [qsTr("Stereo"), qsTr("Left Channel Only"), qsTr("Right Channel Only"), qsTr("Mono (Mix Both)"), qsTr("Swap Channels")]
                    PMenuItem {
                        required property string modelData
                        required property int index
                        text: modelData
                        onTriggered: timeline.setClipValue(timeline.selection.filter(id => !timeline.clipIsVideo(id)), "channels", index)
                    }
                }
            }
            Cmd { command: "clip.createMulticam" }
            AppMenu {
                id: multicamMenu
                title: qsTr("Multi-Camera")
                // The selection's multicam clips, read as the submenu opens
                // and while it shows. Closed, its rows went over the whole
                // selection (one pass each) on every selection change.
                property var picked: []
                property bool anyEnabled: false
                property int cameras: 4
                function readSelection() {
                    picked = ops.selectedMulticams()
                    anyEnabled = timeline.selection.some(id => timeline.multicamEnabled(id))
                    cameras = Math.max(4, picked.length > 0 ? clipOps.cameraCount(picked[0]) : 4)
                }
                onAboutToShow: readSelection()
                Connections {
                    target: timeline
                    enabled: multicamMenu.visible
                    function onSelectionChanged() { multicamMenu.readSelection() }
                }
                Cmd { command: "clip.multicamEnable"; checkable: true; checked: multicamMenu.anyEnabled }
                Cmd { command: "clip.multicamFlatten" }
                PMenuSeparator {}
                Cmd { command: "multicam.view"; checkable: true; checked: Ui.multicamView }
                PMenuSeparator {}
                // Camera N: the selected multicam clip shows that camera
                // whole; without one, a cut at the playhead (the 1-9 keys).
                Repeater {
                    model: multicamMenu.cameras
                    Cmd {
                        required property int index
                        shortcut: { keymap.revision; return index < 9 ? keymap.shortcutText("multicam.angle" + (index + 1)) : "" }
                        text: qsTr("Camera %1").arg(index + 1)
                        checkable: multicamMenu.picked.length > 0
                        checked: { if (!clipMenu.opened) return false; const ids = multicamMenu.picked; return ids.length > 0 && timeline.clip(ids[0]).angle === index }
                        onTriggered: { const ids = ops.selectedMulticams(); if (ids.length > 0) clipOps.setMulticamAngle(ids, index); else win.cutToAngle(index) }
                    }
                }
            }
            Cmd { command: "clip.sourceSettings" }
            AppMenu {
                title: qsTr("Modify")
                Cmd { command: "clip.interpret" }
                Cmd { command: "clip.audioChannels" }
                Cmd { command: "clip.modifyTimecode" }
            }
            AppMenu {
                title: qsTr("Video Options")
                Cmd { command: "clip.frameHoldOptions" }
                Cmd { command: "clip.fieldOptions" }
                Cmd { command: "clip.addFrameHold" }
                Cmd { command: "clip.insertFrameHold" }
                PMenuSeparator {}
                Cmd {
                    command: "clip.scaleToFrame"
                    checkable: true
                    checked: { if (!clipMenu.opened) return false; const id = timeline.selection.find(i => timeline.clipIsVideo(i)); if (!id) return false; const c = timeline.clip(id); return c.fit < 0 ? prefs.mediaScaling === "fit" : c.fit === 1 }
                }
                Cmd { command: "clip.setToFrame" }
                Cmd { command: "clip.fitToFrame" }
                Cmd { command: "clip.fillFrame" }
                AppMenu {
                    title: qsTr("Time Interpolation")
                    Repeater {
                        model: [qsTr("Frame Sampling"), qsTr("Frame Blending"), qsTr("Optical Flow"), qsTr("Shutter Emulation")]
                        PMenuItem {
                            required property string modelData
                            required property int index
                            text: modelData
                            checkable: true
                            checked: { if (!clipMenu.opened) return index === 0; const id = timeline.selection.find(i => timeline.clipIsVideo(i)); return id ? (timeline.clip(id).interpolation || 0) === index : index === 0 }
                            onTriggered: timeline.setClipValue(timeline.selection.filter(i => timeline.clipIsVideo(i)), "interpolation", index)
                        }
                    }
                }
            }
            Cmd { command: "clip.group" }
            Cmd { command: "clip.ungroup" }
            Cmd { command: "clip.centerInFrame" }
            Cmd { command: "clip.nest" }
            PMenuSeparator {}
            Cmd { command: "clip.removeTransitions" }
            Cmd { command: "clip.proxy" }
            PMenuSeparator {}
            AppMenu {
                title: qsTr("Screen Recording")
                Cmd { command: "screen.recordingLook" }
                Cmd { command: "screen.addZoom" }
                Cmd { command: "screen.editZoom" }
                Cmd { command: "screen.autoZoomClicks" }
                Cmd { command: "screen.autoZoomMotion" }
                PMenuSeparator {}
                Cmd { command: "screen.addClickSounds" }
                Cmd { command: "screen.removeClickSounds" }
                Cmd { command: "screen.lookClickSounds"; checkable: true; checked: prefs.screenLookClickSounds === true }
            }
            Cmd { command: "screen.bypassEffects"; checkable: true; checked: clipMenu.opened && timeline.selection.length > 0 && screenTools.stackBypassed(timeline.selection[0]) }
        }
        AppMenu {
            title: qsTr("&Sequence")
            Cmd { command: "sequence.settings" }
            PMenuSeparator {}
            AppMenu {
                title: qsTr("Captions")
                Cmd { command: "captions.add" }
                Cmd { command: "sequence.nextCaption" }
                Cmd { command: "sequence.previousCaption" }
                Cmd { command: "captions.import" }
                Cmd { command: "captions.export" }
                PMenuSeparator {}
                Cmd { command: "captions.transcribe" }
                Cmd { command: "captions.fromTranscript" }
                Cmd { command: "captions.alignScript" }
                PMenuSeparator {}
                Cmd { command: "captions.toggle"; checkable: true; checked: timeline.showCaptions }
            }
            PMenuSeparator {}
            Cmd { command: "sequence.renderEffectsInOut" }
            Cmd { command: "sequence.renderInOut" }
            Cmd { command: "sequence.renderSelection" }
            Cmd { command: "sequence.renderAudio" }
            Cmd { command: "sequence.cancelRender" }
            Cmd { command: "sequence.deleteRenderInOut" }
            Cmd { command: "sequence.deleteRenderFiles" }
            PMenuSeparator {}
            Cmd { command: "sequence.matchFrame" }
            Cmd { command: "sequence.addEdit" }
            Cmd { command: "sequence.addEditAll" }
            Cmd { command: "sequence.extendEdit" }
            Cmd { command: "sequence.videoTransition" }
            Cmd { command: "sequence.audioTransition" }
            Cmd { command: "sequence.defaultTransitions" }
            PMenuSeparator {}
            Cmd { command: "sequence.reverseMatchFrame" }
            Cmd { command: "sequence.revealNested" }
            PMenuSeparator {}
            Cmd { command: "sequence.lift" }
            Cmd { command: "sequence.extract" }
            Cmd { command: "sequence.closeGap" }
            AppMenu {
                title: qsTr("Trim Edit")
                Cmd { command: "sequence.trimMode"; checkable: true; checked: Ui.trimMode }
                Cmd { command: "trim.backward" }
                Cmd { command: "trim.forward" }
                Cmd { command: "trim.backwardMany" }
                Cmd { command: "trim.forwardMany" }
                PMenuSeparator {}
                Cmd { command: "sequence.rippleTrimPrevious" }
                Cmd { command: "sequence.rippleTrimNext" }
                Cmd { command: "sequence.trimPrevious" }
                Cmd { command: "sequence.trimNext" }
            }
            Cmd { command: "sequence.addSubmix" }
            AppMenu {
                title: qsTr("Global Mute")
                objectName: "globalMuteMenu"
                Cmd { command: "audio.muteAll"; checkable: true; checked: prefs.playbackMonitorMute && prefs.playbackMuteScope === "all" }
                Cmd { command: "audio.muteSource"; checkable: true; checked: prefs.playbackMonitorMute && prefs.playbackMuteScope === "source" }
                Cmd { command: "audio.muteProgram"; checkable: true; checked: prefs.playbackMonitorMute && prefs.playbackMuteScope === "program" }
            }
            PMenu {
                title: qsTr("Go to Gap")
                Cmd { command: "sequence.nextGap" }
                Cmd { command: "sequence.previousGap" }
                Cmd { command: "sequence.nextGapTrack" }
                Cmd { command: "sequence.previousGapTrack" }
            }
            PMenuSeparator {}
            Cmd { command: "sequence.zoomIn" }
            Cmd { command: "sequence.zoomOut" }
            Cmd { command: "sequence.zoomFit" }
            Cmd { command: "sequence.sampleView" }
            Cmd { command: "sequence.labelsTrack"; checkable: true; checked: prefs.timelineLabelsTrack === true }
            PMenuSeparator {}
            Cmd { command: "sequence.snap"; checkable: true; checked: Ui.snapping }
            Cmd { command: "sequence.linkedSelection"; checkable: true; checked: timeline.linkedSelection }
            Cmd { command: "sequence.selectionFollowsPlayhead"; checkable: true; checked: Ui.selectionFollowsPlayhead }
            PMenuSeparator {}
            Cmd { command: "sequence.makeSubsequence" }
            Cmd { command: "sequence.normalizeMaster" }
            Cmd { command: "sequence.analyzeLoudness" }
            Cmd { command: "sequence.autoReframe" }
            AppMenu {
                title: qsTr("Format Template")
                Cmd { command: "template.youtubeTutorial" }
                Cmd { command: "template.short" }
                Cmd { command: "template.podcastClip" }
            }
            Cmd { command: "sequence.simplify" }
            Cmd { command: "sequence.sceneDetect" }
            PMenuSeparator {}
            Cmd { command: "sequence.addVideoTrack" }
            Cmd { command: "sequence.addAudioTrack" }
            Cmd { command: "sequence.addTracks" }
            Cmd { command: "sequence.deleteTracks" }
            Cmd { command: "sequence.deleteEmptyTracks" }
        }
        AppMenu {
            title: qsTr("&Markers")
            Cmd { command: "markers.in" }
            Cmd { command: "markers.out" }
            Cmd { command: "markers.clip" }
            Cmd { command: "markers.selection" }
            AppMenu {
                title: qsTr("Mark Split")
                Cmd { command: "markers.splitVideoIn"; text: qsTr("Video In") }
                Cmd { command: "markers.splitVideoOut"; text: qsTr("Video Out") }
                Cmd { command: "markers.splitAudioIn"; text: qsTr("Audio In") }
                Cmd { command: "markers.splitAudioOut"; text: qsTr("Audio Out") }
            }
            PMenuSeparator {}
            Cmd { command: "markers.goIn" }
            Cmd { command: "markers.goOut" }
            AppMenu {
                title: qsTr("Go to Split")
                Cmd { command: "markers.goSplitVideoIn"; text: qsTr("Video In") }
                Cmd { command: "markers.goSplitVideoOut"; text: qsTr("Video Out") }
                Cmd { command: "markers.goSplitAudioIn"; text: qsTr("Audio In") }
                Cmd { command: "markers.goSplitAudioOut"; text: qsTr("Audio Out") }
            }
            PMenuSeparator {}
            Cmd { command: "markers.clearIn" }
            Cmd { command: "markers.clearOut" }
            Cmd { command: "markers.clearInOut" }
            PMenuSeparator {}
            Cmd { command: "markers.add" }
            Cmd { command: "markers.addChapter" }
            Cmd { command: "markers.addFlashCue" }
            Cmd { command: "markers.next" }
            Cmd { command: "markers.previous" }
            PMenuSeparator {}
            Cmd { command: "markers.edit" }
            Cmd { command: "markers.clear" }
            Cmd { command: "markers.clearAll" }
            PMenuSeparator {}
            Cmd { command: "markers.importLabels" }
            Cmd { command: "markers.exportLabels" }
            PMenuSeparator {}
            Cmd { command: "markers.ripple"; checkable: true; checked: prefs.markersRipple }
            Cmd { command: "markers.copyPaste"; checkable: true; checked: ops.markerOptions().copyPaste === true }
            PMenuSeparator {}
            Cmd { command: "review.addNote" }
            Cmd { command: "review.nextNote" }
            Cmd { command: "review.previousNote" }
            Cmd { command: "review.import" }
            Cmd { command: "review.exportCsv" }
            Cmd { command: "review.exportJson" }
        }
        AppMenu {
            title: qsTr("&Graphics and Titles")
            Cmd { command: "graphics.installTemplate" }
            PMenuSeparator {}
            AppMenu {
                title: qsTr("New Layer")
                Cmd { command: "graphics.newTitle" }
                Cmd { command: "graphics.newVerticalText" }
                Cmd { command: "graphics.insertEmoji" }
                Cmd { command: "graphics.newRectangle" }
                Cmd { command: "graphics.newEllipse" }
                Cmd { command: "graphics.newPolygon" }
                Cmd { command: "graphics.newStar" }
                Cmd { command: "graphics.newLayerFromFile" }
            }
            PMenuSeparator {}
            AppMenu {
                title: qsTr("Align")
                Cmd { command: "graphics.alignLeft" }
                Cmd { command: "graphics.alignHCenter" }
                Cmd { command: "graphics.alignRight" }
                PMenuSeparator {}
                Cmd { command: "graphics.alignTop" }
                Cmd { command: "graphics.alignVCenter" }
                Cmd { command: "graphics.alignBottom" }
                PMenuSeparator {}
                Cmd { command: "graphics.distributeH" }
                Cmd { command: "graphics.distributeV" }
            }
            AppMenu {
                title: qsTr("Arrange")
                Cmd { command: "graphics.bringToFront" }
                Cmd { command: "graphics.bringForward" }
                Cmd { command: "graphics.sendBackward" }
                Cmd { command: "graphics.sendToBack" }
            }
            AppMenu {
                title: qsTr("Select")
                Cmd { command: "graphics.selectNextLayer" }
                Cmd { command: "graphics.selectPreviousLayer" }
            }
            PMenuSeparator {}
            Cmd { command: "graphics.upgradeCaption" }
            Cmd { command: "graphics.exportTemplate" }
            PMenuSeparator {}
            Cmd { command: "graphics.replaceFonts" }
        }
        AppMenu {
            title: qsTr("&View")
            Cmd { command: "view.statusBar"; checkable: true; checked: prefs.interfaceStatusBar === true }
            PMenuSeparator {}
            AppMenu {
                title: qsTr("Playback Resolution")
                Cmd { command: "view.resolutionAuto"; text: qsTr("Auto"); checkable: true; checked: Ui.player().resolution === 0 }
                Cmd { command: "view.resolutionFull"; text: qsTr("Full"); checkable: true; checked: Ui.player().resolution === 1 }
                Cmd { command: "view.resolutionHalf"; text: "1/2"; checkable: true; checked: Ui.player().resolution === 2 }
                Cmd { command: "view.resolutionQuarter"; text: "1/4"; checkable: true; checked: Ui.player().resolution === 4 }
                Cmd { command: "view.resolutionEighth"; text: "1/8"; checkable: true; checked: Ui.player().resolution === 8 }
                Cmd { command: "view.resolutionSixteenth"; text: "1/16"; checkable: true; checked: Ui.player().resolution === 16 }
            }
            AppMenu {
                title: qsTr("Paused Resolution")
                Cmd { command: "view.pausedFull"; text: qsTr("Full"); checkable: true; checked: Ui.player().pausedResolution === 1 }
                Cmd { command: "view.pausedHalf"; text: "1/2"; checkable: true; checked: Ui.player().pausedResolution === 2 }
                Cmd { command: "view.pausedQuarter"; text: "1/4"; checkable: true; checked: Ui.player().pausedResolution === 4 }
                Cmd { command: "view.pausedEighth"; text: "1/8"; checkable: true; checked: Ui.player().pausedResolution === 8 }
                Cmd { command: "view.pausedSixteenth"; text: "1/16"; checkable: true; checked: Ui.player().pausedResolution === 16 }
            }
            Cmd { command: "view.highQuality"; checkable: true; checked: Ui.player().highQuality }
            AppMenu {
                title: qsTr("Display Mode")
                Cmd { command: "view.displayComposite"; text: qsTr("Composite Video"); checkable: true; checked: ops.monitor() ? ops.monitor().displayMode === "composite" : true }
                Cmd { command: "view.displayAlpha"; text: qsTr("Alpha"); checkable: true; checked: ops.monitor() ? ops.monitor().displayMode === "alpha" : false }
                PMenuSeparator {}
                Cmd { command: "view.displayAllScopes"; text: qsTr("All Scopes"); checkable: true; checked: programPanel.displayMode === "allScopes" }
                Cmd { command: "view.displayVectorscope"; text: qsTr("Vectorscope"); checkable: true; checked: programPanel.displayMode === "vectorscope" }
                Cmd { command: "view.displayWaveform"; text: qsTr("YC Waveform"); checkable: true; checked: programPanel.displayMode === "ycWaveform" }
                Cmd { command: "view.displayYcbcrParade"; text: qsTr("YCbCr Parade"); checkable: true; checked: programPanel.displayMode === "ycbcrParade" }
                Cmd { command: "view.displayRgbParade"; text: qsTr("RGB Parade"); checkable: true; checked: programPanel.displayMode === "rgbParade" }
                Cmd { command: "view.displayVectWaveYcbcr"; text: qsTr("Vect/YC Wave/YCbCr Parade"); checkable: true; checked: programPanel.displayMode === "vectWaveYcbcr" }
                Cmd { command: "view.displayVectWaveRgb"; text: qsTr("Vect/YC Wave/RGB Parade"); checkable: true; checked: programPanel.displayMode === "vectWaveRgb" }
            }
            AppMenu {
                title: qsTr("Magnification")
                Repeater {
                    model: [["view.magnifyFit", 0], ["view.magnify10", 0.1], ["view.magnify25", 0.25], ["view.magnify50", 0.5], ["view.magnify75", 0.75],
                            ["view.magnify100", 1], ["view.magnify150", 1.5], ["view.magnify200", 2], ["view.magnify400", 4]]
                    Cmd {
                        required property var modelData
                        command: modelData[0]
                        text: modelData[1] === 0 ? qsTr("Fit") : Math.round(modelData[1] * 100) + "%"
                        checkable: true
                        checked: ops.monitor() ? ops.monitor().zoom === modelData[1] : false
                    }
                }
            }
            Cmd { command: "view.transparencyGrid"; checkable: true; checked: ops.monitor() ? ops.monitor().transparencyGrid : false }
            PMenuSeparator {}
            Cmd { command: "view.safeMargins"; checkable: true; checked: Ui.safeMargins }
            Cmd { command: "view.proxies"; checkable: true; checked: program.useProxies }
            PMenuSeparator {}
            Cmd { command: "view.rulers"; checkable: true; checked: prefs.programRulers === true }
            Cmd { command: "view.guides"; checkable: true; checked: prefs.programGuides === true }
            Cmd { command: "view.addGuide" }
            Cmd { command: "view.lockGuides"; checkable: true; checked: prefs.programGuidesLocked === true }
            Cmd { command: "view.clearGuides" }
            AppMenu {
                title: qsTr("Guide Templates")
                Cmd { command: "view.editGuides" }
                PMenuSeparator {}
                Repeater {
                    model: programPanel.guides.templates
                    PMenuItem {
                        required property var modelData
                        text: modelData.name
                        onTriggered: programPanel.guides.applyTemplate(modelData.name, false)
                    }
                }
                PMenuSeparator {}
                Cmd { command: "view.saveGuideTemplate" }
                Cmd { command: "view.importGuides" }
                Cmd { command: "view.exportGuides" }
            }
            Cmd { command: "view.grid"; checkable: true; checked: prefs.programGrid === true }
            Cmd { command: "view.snapGuides"; checkable: true; checked: prefs.programSnapGuides === true }
            AppMenu {
                title: qsTr("Safe Zones")
                Cmd { command: "view.safeZoneOff"; checkable: true; checked: !prefs.screenSafeZone }
                Cmd { command: "view.safeZoneShorts"; checkable: true; checked: prefs.screenSafeZone === "shorts" }
                Cmd { command: "view.safeZoneReels"; checkable: true; checked: prefs.screenSafeZone === "reels" }
                Cmd { command: "view.safeZoneTiktok"; checkable: true; checked: prefs.screenSafeZone === "tiktok" }
            }
            PMenuSeparator {}
            Cmd { command: "monitor.buttonEditor" }
        }
        AppMenu {
            title: qsTr("&Window")
            AppMenu {
                title: qsTr("Workspaces")
                Repeater {
                    model: Ui.menuWorkspaces
                    PMenuItem {
                        required property var modelData
                        text: modelData.name
                        checkable: true
                        checked: Ui.workspace === modelData.id
                        onTriggered: win.switchWorkspace(modelData.id)
                    }
                }
                PMenuSeparator {}
                Cmd { command: "workspace.reset" }
                Cmd { command: "workspace.saveChanges" }
                Cmd { command: "workspace.saveAs" }
                Cmd { command: "workspace.export" }
                Cmd { command: "workspace.import" }
                Cmd { command: "workspace.edit" }
                Cmd { command: "workspace.fromProjects"; checkable: true; checked: prefs.workspaceFromProjects === true }
                AppMenu {
                    title: qsTr("Delete Workspace")
                    enabled: Ui.customWorkspaces.length > 0
                    Repeater {
                        model: Ui.customWorkspaces
                        PMenuItem { required property var modelData; text: modelData.name; onTriggered: Ui.deleteWorkspace(modelData.id) }
                    }
                }
            }
            PMenuSeparator {}
            Cmd { command: "window.home" }
            PMenuSeparator {}
            Cmd { command: "window.maximize" }
            Cmd { command: "window.maximizeActive" }
            Cmd { command: "window.fullScreen"; checkable: true; checked: win.visibility === Window.FullScreen }
            Cmd { command: "window.popProgram"; checkable: true; checked: Ui.programFloating }
            Cmd { command: "window.videoOutput"; checkable: true; checked: videoOutput.shown }
            PMenuSeparator {}
            Cmd { command: "window.voiceEditor" }
            PMenuSeparator {}
            // Projects >: the project's own panel (Shift+1) and each bin
            // opened in a panel of its own.
            AppMenu {
                title: qsTr("Projects")
                objectName: "windowProjects"
                PMenuItem { text: qsTr("Project: %1").arg(project.title); shortcut: Ui.keyText("window.project"); onTriggered: commands.run("window.project") }
                Repeater {
                    model: Object.keys(Ui.panelItems).filter(id => id.startsWith("bin:"))
                    PMenuItem {
                        required property string modelData
                        text: qsTr("Bin: %1").arg(mediaPool.binName(parseInt(modelData.substring(4))))
                        onTriggered: Ui.openBinPanel(parseInt(modelData.substring(4)), false)
                    }
                }
            }
            Cmd { command: "window.effects" }
            Cmd { command: "window.essentialGraphics" }
            Cmd { command: "window.graphicsTemplates" }
            Cmd { command: "window.history" }
            Cmd { command: "window.libraries" }
            Cmd { command: "window.markers" }
            Cmd { command: "window.search" }
            Cmd { command: "window.sequenceIndex" }
            Cmd { command: "window.production" }
            Cmd { command: "window.review" }
            Cmd { command: "window.teamProject" }
            Cmd { command: "window.text" }
            Cmd { command: "window.sound" }
            Cmd { command: "window.browser" }
            Cmd { command: "window.reference" }
            Cmd { command: "window.imageEditor" }
            Cmd { command: "window.info" }
            Cmd { command: "window.metadata" }
            Cmd { command: "window.motion" }
            Cmd { command: "window.timecode" }
            Cmd { command: "window.events" }
            // Extensions: Premiere's panels from add-ons; the Dashboard of
            // modern effects and transitions is built in.
            AppMenu {
                title: qsTr("Extensions")
                objectName: "windowExtensions"
                Cmd { command: "window.dashboard" }
            }
            Cmd { command: "window.properties" }
            Cmd { command: "window.clipGrid" }
            Cmd { command: "window.colorManagement" }
            Cmd { command: "window.progress" }
            Cmd { command: "window.lumetri" }
            Cmd { command: "window.scopes" }
            Cmd { command: "window.source" }
            Cmd { command: "window.effectControls" }
            Cmd { command: "window.audioMixer" }
            Cmd { command: "window.audioAnalysis" }
            Cmd { command: "window.stockAudio" }
            Cmd { command: "window.stockImages" }
            Cmd { command: "window.gifs" }
            Cmd { command: "window.audioClipEffectEditor" }
            Cmd { command: "window.clipMixer" }
            Cmd { command: "window.program" }
            Cmd { command: "window.timeline" }
            PMenuSeparator {}
            Cmd { command: "screen.commandPalette" }
        }
        AppMenu {
            title: qsTr("&Help")
            Cmd { command: "help.help" }
            Cmd { command: "help.shortcuts" }
            Cmd { command: "help.compatibility" }
            Cmd { command: "help.saveReport" }
            PMenuSeparator {}
            // Packaged builds only (updater.h).
            Cmd { command: "help.updates"; visible: updater.available; height: visible ? implicitHeight : 0 }
            Cmd { command: "help.about" }
        }
        }
        // The modes (the Import / Edit / Color / Export tabs) and the
        // workspaces as a menu of the menu bar, where the menus are the
        // system's (macOS): there the tabs have no row of their own. Added
        // only there; in a window's own menu bar it would take the room the
        // tabs sit in.
        Component {
            id: workspacesMenu
            AppMenu {
                title: qsTr("W&orkspaces")
                Repeater {
                    model: [{ id: "import", label: qsTr("Import") }, { id: "edit", label: qsTr("Edit") }, { id: "color", label: qsTr("Color") },
                            { id: "export", label: qsTr("Export") }]
                    PMenuItem {
                        required property var modelData
                        objectName: "modeMenu_" + modelData.id
                        text: modelData.label
                        checkable: true
                        checked: modeTabs.mode === modelData.id
                        enabled: !win.showHome
                        onTriggered: win.setMode(modelData.id)
                    }
                }
                PMenuSeparator {}
                Repeater {
                    model: Ui.menuWorkspaces
                    PMenuItem {
                        required property var modelData
                        text: modelData.name
                        checkable: true
                        checked: Ui.workspace === modelData.id
                        onTriggered: win.switchWorkspace(modelData.id)
                    }
                }
                PMenuSeparator {}
                Cmd { command: "workspace.reset" }
                Cmd { command: "workspace.edit" }
            }
        }
        Component.onCompleted: if (win.nativeMenus) appMenuBar.insertMenu(Math.max(0, appMenuBar.count - 2), workspacesMenu.createObject(appMenuBar))
        // The Import / Edit / Export mode tabs and the project name in the
        // middle, history, preferences and export on the right: the row the
        // old top bar used to take for itself.
        Row {
            id: modeTabs
            parent: win.toolsHost ? win.toolsHost.headerSlot : barRow
            // Placed by x and y, not anchors: an anchor outlives the move to
            // another parent and left the row where the old one put it.
            x: win.toolsHost ? 0 : Math.round((parent.width - width) / 2)
            y: Math.round((parent.height - height) / 2)
            spacing: 2
            // No project on Home: nothing to switch, undo or export.
            // In a panel's header they are left out: the Workspaces menu has them.
            visible: !win.showHome && !win.toolsHost && x > (win.nativeMenus ? 0 : appMenuBar.width) + 12
            readonly property string mode: win.importMode ? "import" : exportDialog && exportDialog.opened ? "export" : Ui.workspaceMode === "color" ? "color" : "edit"
            Repeater {
                model: [{ id: "import", label: qsTr("Import") }, { id: "edit", label: qsTr("Edit") }, { id: "color", label: qsTr("Color") },
                        { id: "export", label: qsTr("Export") }]
                Rectangle {
                    required property var modelData
                    objectName: "modeTab_" + modelData.id
                    readonly property bool current: modeTabs.mode === modelData.id
                    width: modeLabel.implicitWidth + 20
                    height: 20
                    radius: 3
                    color: current ? Style.gray(0.24) : modeMouse.containsMouse ? Style.hover : "transparent"
                    Text {
                        id: modeLabel
                        anchors.centerIn: parent
                        text: modelData.label
                        color: parent.current ? Style.strong : Style.textDim
                        font.pixelSize: Style.small
                        font.weight: parent.current ? Font.DemiBold : Font.Normal
                    }
                    Rectangle { visible: parent.current; anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: 6; rightMargin: 6 } height: 2; radius: 1; color: Style.accent }
                    MouseArea {
                        id: modeMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        // The active Edit or Color tab again: that mode's workspace menu.
                        onClicked: {
                            if (parent.current && (modelData.id === "edit" || modelData.id === "color"))
                                modeWorkspaceMenu.popup(parent, 0, parent.height + 2)
                            else
                                win.setMode(modelData.id)
                        }
                    }
                }
            }
            Item { width: 14; height: 1; visible: titleText.visible }
            Text {
                id: titleText
                // The window's title has it too; in a header only with room.
                visible: !win.toolsHost || win.toolsHost.width >= 900
                anchors.verticalCenter: parent.verticalCenter
                text: project.title + (project.dirty ? qsTr(" · Edited") : "")
                color: Style.textDim
                font.pixelSize: Style.small
            }
        }
        Row {
            id: appTools
            objectName: "appTools"
            parent: win.toolsHost ? win.toolsHost.headerSlot : barRow
            x: win.toolsHost ? (modeTabs.visible ? modeTabs.width + 12 : 0) : parent.width - width - 6
            y: Math.round((parent.height - height) / 2)
            spacing: 2
            visible: !win.showHome
            // With the status bar hidden, what is running shows here.
            Text {
                visible: !prefs.interfaceStatusBar && win.busyText !== ""
                anchors.verticalCenter: parent.verticalCenter
                rightPadding: 8
                text: win.busyText
                color: Style.accentInk
                font.pixelSize: Style.small
            }
            IconButton { icon: "undo"; implicitHeight: 20; implicitWidth: 22; iconSize: 12; tip: qsTr("Undo"); enabled: timeline.canUndo; onClicked: timeline.undo() }
            IconButton { icon: "redo"; implicitHeight: 20; implicitWidth: 22; iconSize: 12; tip: qsTr("Redo"); enabled: timeline.canRedo; onClicked: timeline.redo() }
            IconButton { objectName: "searchButton"; visible: win.toolsRoomy; icon: "search"; implicitHeight: 20; implicitWidth: 22; iconSize: 12; tip: qsTr("Search the open project"); onClicked: commands.run("window.search") }
            // Playback volume: what I hear, not the mix or the export.
            IconButton {
                id: volumeButton
                objectName: "monitorVolumeButton"
                readonly property bool allMuted: prefs.playbackMonitorMute && prefs.playbackMuteScope === "all"
                readonly property real level: allMuted ? 0 : prefs.playbackMonitorVolume
                readonly property string muteText: !prefs.playbackMonitorMute ? "" : prefs.playbackMuteScope === "source" ? qsTr("Source Monitor muted")
                                                   : prefs.playbackMuteScope === "program" ? qsTr("Program Monitor muted") : qsTr("muted")
                icon: level <= 0 ? "speakerMuted" : level < 0.5 ? "speakerLow" : "speaker"
                implicitHeight: 20; implicitWidth: 22; iconSize: 12
                checked: volumePopup.opened || (prefs.playbackMonitorMute && !allMuted)
                tip: qsTr("Playback Volume: %1 (what you hear; the mix and exports don't change)").arg(allMuted ? qsTr("muted") : Math.round(prefs.playbackMonitorVolume * 100) + "%" + (muteText ? ", " + muteText : ""))
                onClicked: volumePopup.opened ? volumePopup.close() : volumePopup.open()
                onRightClicked: prefs.set("playbackMonitorMute", !prefs.playbackMonitorMute)
                Popup {
                    id: volumePopup
                    objectName: "monitorVolumePopup"
                    y: parent.height + 6
                    x: parent.width - width
                    width: 200
                    padding: 10
                    background: Rectangle { color: Style.menu; border.color: Style.tipBorder; radius: 8 }
                    contentItem: ColumnLayout {
                      spacing: 8
                      RowLayout {
                        spacing: 8
                        IconButton {
                            icon: prefs.playbackMonitorMute ? "speakerMuted" : "speaker"
                            iconSize: 13; implicitWidth: 22; implicitHeight: 22
                            tip: prefs.playbackMonitorMute ? qsTr("Unmute") : qsTr("Mute")
                            onClicked: prefs.set("playbackMonitorMute", !prefs.playbackMonitorMute)
                        }
                        PSlider {
                            objectName: "monitorVolumeSlider"
                            Layout.fillWidth: true
                            from: 0; to: 1
                            value: prefs.playbackMonitorVolume
                            onMoved: { prefs.set("playbackMonitorVolume", value); if (prefs.playbackMonitorMute && value > 0) prefs.set("playbackMonitorMute", false) }
                        }
                        Text {
                            Layout.preferredWidth: 32
                            horizontalAlignment: Text.AlignRight
                            text: volumeButton.allMuted ? "—" : Math.round(prefs.playbackMonitorVolume * 100) + "%"
                            color: Style.textDim
                            font.pixelSize: Style.small
                            font.features: { "tnum": 1 }
                        }
                      }
                      // Global Mute's reach: everything, or one monitor.
                      RowLayout {
                        spacing: 8
                        Text { text: qsTr("Mute"); color: Style.textDim; font.pixelSize: Style.small }
                        PComboBox {
                            objectName: "globalMuteScope"
                            Layout.fillWidth: true
                            boxed: true
                            model: [qsTr("All Audio"), qsTr("Source Monitor"), qsTr("Program Monitor")]
                            currentIndex: ["all", "source", "program"].indexOf(prefs.playbackMuteScope)
                            onActivated: (index) => prefs.set("playbackMuteScope", ["all", "source", "program"][index])
                        }
                      }
                    }
                }
            }
            IconButton { visible: win.toolsRoomy; icon: "maximize"; implicitHeight: 20; implicitWidth: 22; iconSize: 12; tip: qsTr("Maximize Video Output"); checked: videoOutput.shown; onClicked: commands.run("window.videoOutput") }
            IconButton { icon: "settings"; implicitHeight: 20; implicitWidth: 22; iconSize: 12; tip: qsTr("Preferences"); onClicked: win.dlg(preferencesLoader).open(0) }
            IconButton { visible: win.toolsRoomy; icon: "help"; implicitHeight: 20; implicitWidth: 22; iconSize: 12; tip: qsTr("Keyboard Shortcuts"); onClicked: win.dlg(keyboardLoader).open() }
            IconButton { visible: win.toolsRoomy; icon: "exportArrow"; implicitHeight: 20; implicitWidth: 22; iconSize: 11; tip: qsTr("Quick Export"); enabled: timeline.duration > 0; onClicked: quickExportDialog.openNow() }
            IconButton { icon: "exportArrow"; implicitHeight: 20; iconSize: 11; text: qsTr("Export"); flat: false; tip: qsTr("Export Media (Ctrl+M)"); onClicked: win.exportDlg().open() }
        }
    }

    // ---- Layout -------------------------------------------------------------------

    DropArea {
        anchors.fill: parent
        keys: ["text/uri-list"]
        // Taken as a copy, said back to the system: a drop that isn't
        // accepted is one macOS slides back to Finder, though the files
        // were imported.
        onEntered: (drag) => drag.accept(Qt.CopyAction)
        onDropped: (drop) => {
            if (drop.hasUrls) {
                drop.accept(Qt.CopyAction)
                project.openOrImport(drop.urls)
                // A project leaves Home once it has opened (onOpenFinished).
                if (!project.opening)
                    win.showHome = false
            }
        }
    }

    // The panels exist once; maximizing (`) lets one fill the window.
    // Every panel exists once, waiting here until a frame shows it.
    Item {
        id: panelPool
        visible: false
        Monitor { id: sourcePanel; isSource: true }
        EffectControls { id: effectControlsPanel }
        LumetriPanel { id: lumetriPanel }
        Monitor { id: programPanel; isSource: false }
        ProjectPanel { id: projectPanel }
        // Source clip markers follow the project's read/write state.
        Binding { target: mediaPool; property: "markersReadOnly"; value: projectPanel.readOnly }
        EffectsPanel { id: effectsPanel }
        EssentialGraphics { id: graphicsPanel }
        TextPanel { id: textPanel }
        SequenceIndexPanel { id: sequenceIndexPanel }
        ProgressPanel { id: progressPanel }
        TimecodePanel { id: timecodePanel }
        // Made when a frame first shows them (Ui.ensurePanel), as bins are:
        // rarely opened panels whose Items nothing else reads (#26).
        Component { id: clipGridPanelComponent; ClipGrid {} }
        Component { id: eventsPanelComponent; EventsPanel {} }
        Component { id: librariesPanelComponent; LibrariesPanel {} }
        Component { id: reviewPanelComponent; ReviewPanel {} }
        Component { id: teamPanelComponent; TeamPanel {} }
        Component { id: audioAnalysisPanelComponent; AudioAnalysisPanel {} }
        Component { id: historyPanelComponent; HistoryPanel {} }
        Component { id: imageEditorPanelComponent; ImageEditor {} }
        Component { id: infoPanelComponent; InfoPanel {} }
        Component { id: referencePanelComponent; ReferenceMonitor {} }
        Component { id: markersPanelComponent; MarkersPanel {} }
        Component { id: templatesPanelComponent; GraphicsTemplatesPanel {} }
        Component { id: metadataPanelComponent; MetadataPanel {} }
        Component { id: productionPanelComponent; ProductionPanel {} }
        Component { id: stockAudioPanelComponent; StockAudioPanel {} }
        Component { id: colorManagementPanelComponent; ColorManagementPanel {} }
        Component { id: searchPanelComponent; SearchPanel {} }
        Component { id: mixerPanelComponent; AudioMixer {} }
        Component { id: clipMixerPanelComponent; AudioMixer { clipMixer: true } }
        Component { id: scopesPanelComponent; ScopesPanel {} }
        Component { id: soundPanelComponent; EssentialSound {} }
        Component { id: browserPanelComponent; MediaBrowser {} }
        Component { id: propertiesPanelComponent; PropertiesPanel {} }
        Component { id: motionPanelComponent; MotionPanel {} }
        Component { id: stockImagesPanelComponent; StockImagesPanel {} }
        Component { id: gifsPanelComponent; GifsPanel {} }
        Component {
            id: binPanelComponent
            ProjectPanel {}
        }
        Component.onCompleted: {
            Ui.binPanelFactory = (binId) => binPanelComponent.createObject(panelPool, { rootBin: binId })
            Ui.panelFactories = { clipGrid: clipGridPanelComponent, events: eventsPanelComponent, libraries: librariesPanelComponent,
                                  review: reviewPanelComponent, teamProject: teamPanelComponent, audioAnalysis: audioAnalysisPanelComponent,
                                  history: historyPanelComponent, imageEditor: imageEditorPanelComponent, info: infoPanelComponent, reference: referencePanelComponent, markers: markersPanelComponent, templates: templatesPanelComponent, metadata: metadataPanelComponent, production: productionPanelComponent, stockAudio: stockAudioPanelComponent, colorManagement: colorManagementPanelComponent, search: searchPanelComponent,
                                  mixer: mixerPanelComponent, clipMixer: clipMixerPanelComponent, scopes: scopesPanelComponent, sound: soundPanelComponent,
                                  browser: browserPanelComponent, properties: propertiesPanelComponent, motion: motionPanelComponent,
                                  stockImages: stockImagesPanelComponent, gifs: gifsPanelComponent }
            Ui.panelPool = panelPool
            Ui.mainWindow = win
            Ui.panelItems = { source: sourcePanel, effectControls: effectControlsPanel, lumetri: lumetriPanel,
                              program: programPanel, project: projectPanel, effects: effectsPanel,
                              graphics: graphicsPanel, text: textPanel, progress: progressPanel,
                              timecode: timecodePanel, sequenceIndex: sequenceIndexPanel }
            // Bin tabs and windows saved in the layout come back with it.
            win.restoreBinPanels()
            // Out of the window while waiting (still hidden, so the panels'
            // stale checks hold): Qt walks every item in a window each frame
            // a visibility or stacking change happens (a clip scrolling into
            // view), and the waiting panels were half of all items.
            Qt.callLater(() => { panelPool.parent = null })
        }
    }

    // Undocked panels, one window per floating slot. The windows are made
    // again when the set of slots changes, so first their panels go back
    // to the pool rather than being destroyed with them.
    property var floatSlots: []
    // Is this panel shown by a floating window's frame? The frame is the
    // nearest ancestor that says whether it floats.
    function inFloatingWindow(item) {
        for (let p = item ? item.parent : null; p; p = p.parent)
            if (p.floating !== undefined)
                return p.floating === true
        return false
    }
    function syncFloating() {
        const slots = Ui.floatingSlots
        if (JSON.stringify(slots) === JSON.stringify(floatSlots))
            return
        for (const id of Object.keys(Ui.panelItems)) {
            const item = Ui.panelItems[id]
            if (inFloatingWindow(item)) {
                item.anchors.fill = undefined
                item.parent = panelPool
            }
        }
        floatSlots = slots
    }
    Connections { target: Ui; function onFloatingSlotsChanged() { win.syncFloating() } }
    Instantiator {
        model: win.floatSlots
        delegate: FloatingPanel {
            required property string modelData
            slot: modelData
            transientParent: win
        }
    }

    function restoreBinPanels() {
        for (const slot of Object.keys(Ui.layout.frames || {}))
            for (const id of Ui.layout.frames[slot] || [])
                if (String(id).startsWith("bin:"))
                    Ui.ensureBinPanel(Number(id.slice(4)))
    }
    Connections { target: Ui; function onLayoutChanged() { win.restoreBinPanels() } }
    function switchWorkspace(id) {
        Ui.applyWorkspace(id)
        applySizes()
    }
    // Frame sizes as fractions of the window, so a workspace fits any screen.
    function currentSizes() {
        const w = Math.max(1, win.width), h = Math.max(1, win.height)
        return { a: frameA.visible ? frameA.width / w : 0, c: frameC.visible ? frameC.width / w : 0, d: frameD.width / w, top: topRow.height / h, tools: toolsFrame.width, meters: metersFrame.width }
    }
    function applySizes() {
        if (win.width < 100 || win.height < 100)
            return
        const sizes = Ui.layout.sizes || { a: 0.42, c: 0, d: 0.25, top: 0.5 }
        topRow.SplitView.preferredHeight = Math.max(240, win.height * sizes.top)
        frameA.SplitView.preferredWidth = Math.max(260, win.width * sizes.a)
        frameC.SplitView.preferredWidth = Math.max(240, win.width * (sizes.c || 0.24))
        frameD.SplitView.preferredWidth = Math.max(240, win.width * sizes.d)
        toolsFrame.SplitView.preferredWidth = toolsFrame.fitWidth(Math.max(40, Math.min(260, sizes.tools || 40)))
        metersFrame.SplitView.preferredWidth = Math.max(48, Math.min(220, sizes.meters || 48))
    }
    // The window resized: the frames keep their fractions of it (a drag
    // saves new fractions), once per event loop turn. Not mid-drag, nor
    // before a drag's sizes are saved.
    function refitSizes() {
        if (layoutSplit.resizing || topRow.resizing || bottomRow.resizing || sizeSaver.running)
            return
        applySizes()
    }
    onWidthChanged: Qt.callLater(refitSizes)
    onHeightChanged: Qt.callLater(refitSizes)
    // Remember the sizes I drag the frames to, per workspace.
    Timer {
        id: sizeSaver
        interval: 600
        onTriggered: {
            const next = Ui.copyLayout()
            next.sizes = win.currentSizes()
            Ui.commit(next)
        }
    }

    component TimelinePanels: Panel {
        panelId: "timeline"
        square: true
        // One tab per open sequence, as in Premiere.
        titles: timeline.openSequences.map(s => s.name)
        current: Math.max(0, timeline.openSequences.findIndex(s => s.id === timeline.activeSequence))
        closable: timeline.openSequences.length > 1 ? timeline.openSequences.map((s, i) => i) : []
        onTabClicked: (index) => timeline.openSequence(timeline.openSequences[index].id)
        onTabClosed: (index) => timeline.closeSequence(timeline.openSequences[index].id)
        reorderable: true
        onTabMoved: (from, to) => timeline.moveOpenSequence(from, to)
        onTabMenu: (index) => view.openSequenceMenu()
        property alias timelineView: view
        page: 0
        // A Voice sequence has the recording bar over its timeline.
        Item {
            Loader {
                id: voiceBar
                anchors { left: parent.left; right: parent.right; top: parent.top }
                height: active ? 36 : 0
                active: Ui.voiceActive
                source: "VoiceBar.qml"
            }
            TimelinePanel { id: view; anchors { left: parent.left; right: parent.right; top: voiceBar.bottom; bottom: parent.bottom } }
        }
    }

    // The split view and full-window overlays share a single rectangle.
    // Size them directly, without a layout pass around a single child.
    Item {
        anchors.fill: parent

        SplitView {
            id: layoutSplit
            anchors.fill: parent
            anchors.margins: 4
            visible: !maxFrame.visible && Ui.maximizedPanel !== "timeline"
            // Covered by Home or Import: out of the Tab order.
            enabled: !win.overlayShown
            orientation: Qt.Vertical
            handle: Rectangle {
                implicitHeight: 4
                color: SplitHandle.pressed ? Style.accent : SplitHandle.hovered ? Style.splitHover : Style.window
            }

            SplitView {
                id: topRow
                SplitView.preferredHeight: win.height * 0.5
                SplitView.minimumHeight: 240
                orientation: Qt.Horizontal
                onHeightChanged: if (layoutSplit.resizing) sizeSaver.restart()
                handle: Rectangle {
                    implicitWidth: 4
                    color: SplitHandle.pressed ? Style.accent : SplitHandle.hovered ? Style.splitHover : Style.window
                }
                DockFrame { id: frameA; slot: "A"; visible: (Ui.layout.frames.A || []).length > 0 || win.dragRevealA; SplitView.preferredWidth: win.width * 0.42; SplitView.minimumWidth: 260; onWidthChanged: if (topRow.resizing) sizeSaver.restart() }
                DockFrame { id: frameB; slot: "B"; SplitView.fillWidth: true; SplitView.minimumWidth: 320 }
                DockFrame {
                    id: frameC
                    slot: "C"
                    visible: (Ui.layout.frames.C || []).length > 0 || win.dragRevealC
                    SplitView.preferredWidth: win.width * 0.24
                    SplitView.minimumWidth: 240
                    onWidthChanged: if (topRow.resizing) sizeSaver.restart()
                }
            }
            SplitView {
                id: bottomRow
                SplitView.fillHeight: true
                SplitView.minimumHeight: 220
                orientation: Qt.Horizontal
                handle: Rectangle {
                    implicitWidth: 4
                    color: SplitHandle.pressed ? Style.accent : SplitHandle.hovered ? Style.splitHover : Style.window
                }
                DockFrame { id: frameD; slot: "D"; visible: !win.colorWorkspace && ((Ui.layout.frames.D || []).length > 0 || win.dragRevealD); SplitView.preferredWidth: 420; SplitView.minimumWidth: 240; onWidthChanged: if (bottomRow.resizing) sizeSaver.restart() }
                // Drag its edges to widen it: the buttons wrap into more columns.
                ToolsPanel {
                    id: toolsFrame; objectName: "toolsPanel"; SplitView.preferredWidth: 40; SplitView.minimumWidth: 40; SplitView.maximumWidth: 260
                    onWidthChanged: if (bottomRow.resizing) sizeSaver.restart()
                    // Let go of the divider and the strip snaps to fit its columns.
                    Connections {
                        target: bottomRow
                        function onResizingChanged() { if (!bottomRow.resizing) toolsFrame.SplitView.preferredWidth = toolsFrame.fitWidth(toolsFrame.width) }
                    }
                }
                TimelinePanels { id: timelineFrame; visible: !win.colorWorkspace; SplitView.fillWidth: visible; SplitView.minimumWidth: 500 }
                // The Color workspace grades here instead of cutting.
                ColorPanel { id: colorPanel; objectName: "colorPanel"; visible: win.colorWorkspace; SplitView.fillWidth: visible; SplitView.minimumWidth: 500 }
                // Drag the divider to widen the meters (and their fader).
                AudioMeters {
                    id: metersFrame; visible: !win.colorWorkspace; SplitView.preferredWidth: 96; SplitView.minimumWidth: 48; SplitView.maximumWidth: 260
                    onWidthChanged: if (bottomRow.resizing) sizeSaver.restart()
                }
            }
        }

        // Where an upright divider meets the one between the top and bottom
        // rows: a drag there moves both at once, under the four-way
        // cursor, as Premiere's panel corners do. One joint per divider
        // that ends on that line.
        Item {
            id: joints
            objectName: "splitJoints"
            anchors.fill: layoutSplit
            visible: layoutSplit.visible
            z: 5
            // {item, side}: the panel the divider sizes, and which of its
            // edges the divider is on (1 right, -1 left).
            readonly property var list: [{ item: frameA, side: 1 }, { item: frameC, side: -1 },
                                         { item: frameD, side: 1 }, { item: metersFrame, side: -1 }].filter(j => j.item.visible)
            readonly property real lineY: topRow.height + 2
            Repeater {
                model: joints.list.length
                MouseArea {
                    id: joint
                    required property int index
                    readonly property var entry: joints.list[index] || ({ item: null, side: 1 })
                    objectName: "splitJoint" + index
                    readonly property real edgeX: entry.item ? entry.item.x + (entry.side > 0 ? entry.item.width + 2 : -2) : 0
                    x: edgeX - 7
                    y: joints.lineY - 7
                    width: 14
                    height: 14
                    hoverEnabled: true
                    preventStealing: true
                    // The app's own four-way arrows (Qt's is a coarse bitmap on macOS).
                    cursorShape: Qt.SizeAllCursor
                    MoveCursor {}
                    property point pressAt
                    property real startWidth: 0
                    property real startHeight: 0
                    onPressed: (event) => {
                        pressAt = mapToItem(joints, event.x, event.y)
                        startWidth = entry.item.width
                        startHeight = topRow.height
                    }
                    onPositionChanged: (event) => {
                        if (!pressed || !entry.item)
                            return
                        const at = mapToItem(joints, event.x, event.y)
                        // The split views keep their own minimums.
                        entry.item.SplitView.preferredWidth = Math.max(40, startWidth + entry.side * (at.x - pressAt.x))
                        topRow.SplitView.preferredHeight = Math.max(240, Math.min(joints.height - 224, startHeight + at.y - pressAt.y))
                    }
                    onReleased: sizeSaver.restart()
                    Rectangle {
                        anchors.centerIn: parent
                        width: 8
                        height: 8
                        radius: 1
                        visible: joint.containsMouse || joint.pressed
                        color: joint.pressed ? Style.accent : Style.gray(0.35)
                    }
                }
            }
        }

        // Maximized frame (`): the same panel Items move into this frame
        // while it shows; the timeline gets a second view of its own.
        DockFrame {
            id: maxFrame
            anchors.fill: parent
            anchors.margins: 4
            slot: "max"
            showSlot: Ui.maximizedPanel !== "" && Ui.maximizedPanel !== "timeline" && !Ui.isFloating(Ui.frameOf(Ui.maximizedPanel)) ? Ui.frameOf(Ui.maximizedPanel) : ""
            visible: showSlot !== ""
            enabled: !win.overlayShown
        }
        Loader {
            id: maxTimelineLoader
            anchors.fill: parent
            anchors.margins: 4
            enabled: !win.overlayShown
            active: Ui.maximizedPanel === "timeline"
            sourceComponent: maxTimeline
        }
        Component { id: maxTimeline; TimelinePanels {} }

        ImportMode {
            id: importPage
            objectName: "importMode"
            anchors.fill: visible ? parent : undefined
            visible: win.importMode && !win.showHome
            onFinished: win.importMode = false
        }
        HomeScreen {
            objectName: "homeScreen"
            anchors.fill: visible ? parent : undefined
            visible: win.showHome
            onNewProject: { commands.run("file.newProject"); win.showHome = false }
            onOpenProject: commands.run("file.open")
            onOpenRecent: (path, modifiers) => win.openPath(path, modifiers)
        }
    }
    // The timeline on screen: maximized (`), it's the second view, and
    // zoom, page and reveal commands act on that one.
    readonly property Item timelinePanel: maxTimelineLoader.item ? maxTimelineLoader.item.timelineView : timelineFrame.timelineView
    readonly property bool colorWorkspace: Ui.workspaceMode === "color"
    // Color Monitor: Solo draws only the current clip; Clip mode limits the
    // ruler to it and loops it. The current clip is read only while either is on.
    readonly property int colorCurrentClip: colorWorkspace && (prefs.colorSolo || prefs.colorClipMode)
                                            ? (Ui.clipGrid && Ui.clipGrid.visible ? Ui.clipGrid.currentId : timeline.topVideoClipAt(program.position)) : 0
    Binding { target: program; property: "soloClip"; value: win.colorWorkspace && prefs.colorSolo ? win.colorCurrentClip : 0 }
    Binding {
        target: Ui
        property: "colorClipRange"
        value: { const c = win.colorWorkspace && prefs.colorClipMode && win.colorCurrentClip > 0 ? timeline.clip(win.colorCurrentClip) : null; return c && c.clipId ? { start: c.start, end: c.start + c.length } : null }
    }
    property bool colorLoopActive: false
    property bool colorLoopRestore: false
    function playClipLoop() {
        const r = Ui.colorClipRange
        colorLoopRestore = program.loop
        program.loop = true
        colorLoopActive = true
        program.playRange(r.start, r.end)
    }
    Connections {
        target: program
        enabled: win.colorLoopActive
        function onPlayingChanged() {
            if (!program.playing) {
                win.colorLoopActive = false
                program.loop = win.colorLoopRestore
            }
        }
    }

    // Premiere's status bar: what the current tool does.
    readonly property var toolHints: ({
        select: qsTr("Click to select, or click in empty space and drag to marquee select. Use Shift for more clips, drag edges to trim."),
        trackForward: qsTr("Click to select this and every clip after it on all tracks. Use Shift for one track."),
        trackBackward: qsTr("Click to select this and every clip before it on all tracks. Use Shift for one track."),
        ripple: qsTr("Drag a clip edge to ripple trim; later clips move to close or open the gap."),
        roll: qsTr("Drag an edit point to roll it; the neighbor trims the opposite way."),
        razor: qsTr("Click to split clip into two. Use Shift for all tracks."),
        slip: qsTr("Drag a clip to change its In and Out points while it stays in place."),
        hand: qsTr("Drag to scroll the timeline, or pan the monitor when zoomed in."),
        type: qsTr("Click in the Program Monitor to add text.")
    })
    // The status bar (View > Status Bar): the tool's hint and what is
    // running. Off unless asked for; the hint is a row of the window.
    footer: Rectangle {
        objectName: "statusBar"
        visible: prefs.interfaceStatusBar === true
        height: visible ? 22 : 0
        color: Style.header
        Rectangle { width: parent.width; height: 1; color: Style.border }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            x: 10
            width: parent.width - 220
            text: Ui.statusHint !== "" ? Ui.statusHint : win.toolHints[Ui.tool] || ""
            color: Style.textDim
            font.pixelSize: Style.small
            elide: Text.ElideRight
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            anchors.right: parent.right
            anchors.rightMargin: 10
            text: win.busyText
            color: Style.accentInk
            font.pixelSize: Style.small
        }
    }

    // ---- Overlays ----------------------------------------------------------------

    Connections {
        target: prefs
        function onChanged(key) {
            if (key === "playbackMonitorVolume" || key === "playbackMonitorMute" || key === "playbackMuteScope")
                win.applyMute()
        }
        // System Compatibility Report: at startup only when something's
        // wrong; from Help always, with what the machine is.
        function onCompatibilityChecked(issues, always, summary) {
            if (issues.length === 0 && !always)
                return
            let text = issues.length > 0 ? issues.map(i => "• " + i.title + (i.detail ? "\n   " + i.detail : "")).join("\n\n")
                                         : qsTr("No problems found.")
            if (always && summary.os !== undefined) {
                text += "\n\n" + qsTr("%1 · %2 CPU threads · %3 GB RAM · GPU memory: %4")
                    .arg(summary.os).arg(summary.cpus).arg(Number(summary.ramGb).toFixed(1))
                    .arg(summary.gpuMemoryMb > 0 ? (summary.gpuIntegrated ? qsTr("%1 GB, shared with the system") : qsTr("%1 GB")).arg((summary.gpuMemoryMb / 1024).toFixed(1))
                                                 : qsTr("not reported"))
                // Which GPU, which driver and what draws, decodes and exports.
                if (summary.gpuName)
                    text += "\n" + qsTr("GPU: %1").arg(summary.gpuName) + (summary.gpuDriver ? " · " + qsTr("driver %1").arg(summary.gpuDriver) : "")
                const uses = []
                if (summary.interface) uses.push(qsTr("Interface: %1").arg(summary.interface))
                if (summary.decode) uses.push(qsTr("Decode: %1").arg(summary.decode))
                if (summary.export) uses.push(qsTr("Export: %1").arg(summary.export))
                if (uses.length > 0)
                    text += "\n" + uses.join(" · ")
            }
            // A machine short on RAM or GPU memory: the settings that suit
            // it are one button away, not a paragraph of advice.
            const lowEnd = issues.some(i => i.id === "ram" || i.id === "cpu-slow" || (i.id || "").startsWith("gpu-"))
            const applyLowEnd = () => {
                const changed = prefs.applyLowEndSettings()
                toast.show(changed.length > 0 ? qsTr("Low-end settings applied: %1").arg(changed.join("; "))
                                              : qsTr("The low-end settings were already in use"))
            }
            if (always) {
                confirm.ask(qsTr("System Compatibility Report"), text, qsTr("OK"), () => {},
                            lowEnd ? qsTr("Apply Low-End Settings") : "", lowEnd ? applyLowEnd : null)
            } else if (lowEnd) {
                const shown = issues.map(i => i.id).filter(id => id)
                confirm.ask(qsTr("System Compatibility Report"), text + "\n\n" + qsTr("Preferences > Graphics has these settings too."),
                            qsTr("Apply Low-End Settings"), applyLowEnd,
                            qsTr("Don't Show Again"), () => {
                                const dismissed = (prefs.generalCompatibilityDismissed || []).slice()
                                for (const id of shown)
                                    if (!dismissed.includes(id))
                                        dismissed.push(id)
                                prefs.set("generalCompatibilityDismissed", dismissed)
                            })
            } else {
                // Don't Show Again silences the issues shown, not the check:
                // a new problem (a driver change, a full disk) still shows.
                const shown = issues.map(i => i.id).filter(id => id)
                confirm.ask(qsTr("System Compatibility Report"), text, qsTr("OK"), () => {},
                            qsTr("Don't Show Again"), () => {
                                const dismissed = (prefs.generalCompatibilityDismissed || []).slice()
                                for (const id of shown)
                                    if (!dismissed.includes(id))
                                        dismissed.push(id)
                                prefs.set("generalCompatibilityDismissed", dismissed)
                            })
            }
            // With a button that changes settings there is a Cancel too.
            confirm.informOnly = always || !lowEnd
            confirm.extraText = qsTr("Copy Report")
            confirm.onExtra = () => { keymap.copyText(prefs.systemReport()); toast.show(qsTr("Copied the system report")) }
        }
    }
    // An empty side frame opens to take a dragged panel only once the tab
    // comes near that side, then stays for the rest of the drag. It used to
    // open as soon as any tab drag began, so the monitors shrank and every
    // panel jumped under the pointer at the start of each drag.
    property bool dragRevealA: false
    property bool dragRevealC: false
    property bool dragRevealD: false
    Connections {
        target: dragProxy
        enabled: Ui.dragPanel !== ""
        function onXChanged() {
            const center = dragProxy.x + dragProxy.width / 2
            // The top row's sides, or the bottom row's left for frame D.
            const low = dragProxy.y + dragProxy.height / 2 > layoutSplit.y + topRow.height
            if (center < 140 && low)
                win.dragRevealD = true
            else if (center < 140)
                win.dragRevealA = true
            else if (center > win.width - 140 && !low)
                win.dragRevealC = true
        }
    }
    Connections {
        target: Ui
        function onDragPanelChanged() {
            if (Ui.dragPanel === "") {
                win.dragRevealA = false
                win.dragRevealC = false
                win.dragRevealD = false
            }
        }
    }
    // What a drag carries: a small chip just below and right of the
    // pointer, as macOS draws a dragged file, so it never covers the spot
    // being aimed at. The proxy itself is a point at the pointer (callers
    // centre it there), which is what drop targets test.
    Item {
        id: dragProxy
        property string label
        // Where the drag began, for the chip to glide back to when nothing
        // takes the drop.
        property point origin
        z: 1000
        width: 2
        height: 2
        visible: Drag.active
        Drag.keys: ["a1edit/media"]
        Drag.hotSpot.x: 1
        Drag.hotSpot.y: 1
        // The drop target the drag was last over (one that took it in), so
        // when the drag ends the chip knows whether it was taken; the
        // MouseArea that carries it finishes the drop itself.
        property var overTarget: null
        Drag.onTargetChanged: if (Drag.active) overTarget = Drag.target
        // Whether this drag carries media (not a panel being docked),
        // noted as it starts: by the time it ends the media is let go.
        property bool mediaDrag: false
        property string dragKind: "film"
        onVisibleChanged: {
            if (visible) {
                origin = Qt.point(x, y)
                overTarget = null
                mediaDrag = !!Ui.dragMedia
                dragKind = chip.kind
            } else if (mediaDrag) {
                mediaDrag = false
                land(overTarget !== null)
            }
        }
        // More than one item picked and this one among them: the chip says
        // how many go.
        readonly property int count: {
            const m = Ui.dragMedia
            const sel = Ui.projectSelection || []
            return m && m.path && sel.length > 1 && sel.indexOf(m.path) >= 0 ? sel.length : 1
        }
        DragChip {
            id: chip
            x: 12
            y: 14
            label: dragProxy.label
            count: dragProxy.count
            kind: Ui.dragMedia ? (Ui.dragMedia.isBin ? "folder" : Ui.dragMedia.isSequence ? "sequence" : Ui.dragMedia.type !== undefined || Ui.dragMedia.transition !== undefined ? "fx" : !Ui.dragMedia.hasVideo && Ui.dragMedia.hasAudio ? "speaker" : "film") : "film"
            opacity: Ui.dropPreview ? 0 : 1
        }
        // A drop taken: the chip settles where it fell; refused: it glides
        // back to where the drag began, as a Finder drag does.
        function land(taken) {
            landing.label = label
            landing.count = count
            landing.kind = dragKind
            landing.x = x + 12
            landing.y = y + 14
            landing.scale = 1
            landing.opacity = Ui.dropPreview ? 0 : 1
            landing.backX = origin.x + 12
            landing.backY = origin.y + 14
            if (taken) settle.restart(); else goBack.restart()
        }
    }
    DragChip {
        id: landing
        objectName: "dragLanding"
        z: 1000
        visible: settle.running || goBack.running
        property real backX
        property real backY
        ParallelAnimation {
            id: settle
            NumberAnimation { target: landing; property: "scale"; to: 0.82; duration: Style.motion(140); easing.type: Easing.OutCubic }
            NumberAnimation { target: landing; property: "opacity"; to: 0; duration: Style.motion(140); easing.type: Easing.OutCubic }
        }
        SequentialAnimation {
            id: goBack
            ParallelAnimation {
                NumberAnimation { target: landing; property: "x"; to: landing.backX; duration: Style.motion(220); easing.type: Easing.OutCubic }
                NumberAnimation { target: landing; property: "y"; to: landing.backY; duration: Style.motion(220); easing.type: Easing.OutCubic }
            }
            NumberAnimation { target: landing; property: "opacity"; to: 0; duration: Style.motion(90) }
        }
    }

    // A background task's progress (Process Audio, Spectral Repair), with
    // Cancel; only there while one reports progress.
    Rectangle {
        objectName: "taskProgress"
        visible: clipOps.progress >= 0
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 70
        z: 1999
        width: 340
        height: 34
        radius: Style.radius
        color: Style.gray(0.16)
        border.color: Style.border
        Text {
            x: 10
            anchors.verticalCenter: parent.verticalCenter
            width: 150
            elide: Text.ElideRight
            text: clipOps.task
            color: Style.text
            font.pixelSize: Style.small
        }
        Rectangle {
            x: 166
            anchors.verticalCenter: parent.verticalCenter
            width: 90
            height: 6
            radius: 3
            color: Style.gray(0.08)
            Rectangle { width: parent.width * Math.max(0, clipOps.progress); height: parent.height; radius: 3; color: Style.accent }
        }
        PButton {
            objectName: "taskCancel"
            anchors.right: parent.right
            anchors.rightMargin: 6
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Cancel")
            onClicked: clipOps.cancelTask()
        }
    }

    Toast {
        id: toast
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 30
        z: 2000
        enabled: prefs.generalEventMessages
    }

    // Export Media is made when first wanted: building it reads the
    // exporter's presets and capabilities, which probe the encoders.
    Loader { id: exportLoader; active: scripted; sourceComponent: Component { ExportDialog {} } }
    readonly property var exportDialog: exportLoader.item
    function exportDlg() { return dlg(exportLoader) }
    // General > Import into project brings the finished file in, whether
    // or not the Export dialog was ever opened.
    Connections {
        target: exporter
        function onImportRequested(path) { mediaPool.importFiles([path], Ui.projectBin) }
    }
    ExportFrameDialog { id: exportFrameDialog }
    QuickExportDialog { id: quickExportDialog }
    WatchFoldersDialog { id: watchFoldersDialog; objectName: "watchFoldersDialog" }
    // The biggest dialogs (a seventh of the window's start between them)
    // are made just after the first frame, in slices between frames, or at
    // once when first wanted: win.dlg(loader) returns the dialog, finishing
    // it if it's still being made. Scripted runs make them up front.
    function dlg(loader) {
        loader.asynchronous = false
        loader.active = true
        return loader.item
    }
    Loader { id: preferencesLoader; asynchronous: !scripted; active: scripted; sourceComponent: Component { PreferencesDialog {} } }
    Loader { id: keyboardLoader; asynchronous: !scripted; active: scripted; sourceComponent: Component { KeyboardDialog {} } }
    Loader { id: sequenceLoader; asynchronous: !scripted; active: scripted; sourceComponent: Component { SequenceDialog {} } }
    readonly property var preferencesDialog: preferencesLoader.item
    readonly property var keyboardDialog: keyboardLoader.item
    readonly property var sequenceDialog: sequenceLoader.item
    Timer {
        interval: 300
        running: true
        onTriggered: { for (const l of [preferencesLoader, keyboardLoader, sequenceLoader]) l.active = true }
    }
    // Built when first opened (they were most of the launch cost of the
    // dialogs: ProjectSettings ~10 ms, NewItem ~3, MetadataDisplay ~2).
    Loader { id: projectSettingsLoader; active: scripted; sourceComponent: Component { ProjectSettingsDialog {} } }
    Loader { id: newItemLoader; active: scripted; sourceComponent: Component { NewItemDialog {} } }
    Loader { id: metadataDisplayLoader; active: scripted; sourceComponent: Component { MetadataDisplayDialog {} } }
    readonly property var projectSettingsDialog: projectSettingsLoader.item
    readonly property var newItemDialog: newItemLoader.item
    MixerTracksDialog { id: mixerTracksDialog; objectName: "mixerTracksDialog" }
    Connections {
        target: Ui
        function onBindCommandRequested(command) {
            win.dlg(keyboardLoader).open()
            keyboardDialog.selectCommand(command)
        }
    }
    ResetDialog { id: resetDialog }
    property int resetAtLaunch: 0 // set by main.cpp: 1 Alt held, 2 Alt+Shift
    onResetAtLaunchChanged: if (resetAtLaunch > 0) Qt.callLater(() => resetDialog.openAtLaunch(resetAtLaunch === 2))
    SpeedDialog { id: speedDialog }
    FrameHoldDialog { id: frameHoldDialog }
    FieldOptionsDialog { id: fieldOptionsDialog }
    SourceSettingsDialog { id: sourceSettingsDialog }
    // Command dialogs stay alive after their first use. Scripts can also access them directly.
    Loader { id: audioChannelsLoader; active: scripted; sourceComponent: Component { AudioChannelsDialog { objectName: "audioChannelsDialog" } } }
    readonly property var audioChannelsDialog: audioChannelsLoader.item
    OverlaySettingsDialog { id: overlaySettingsDialog }
    // Gang Source and Program: either playhead moving takes the other the
    // same distance.
    QtObject {
        id: gang
        property real sourceLast: 0
        property real programLast: 0
        property bool moving: false
        function arm() { sourceLast = source.position; programLast = program.position }
    }
    Connections { target: Ui; function onGangMonitorsChanged() { gang.arm() } }
    Connections {
        target: program
        function onPositionChanged() {
            const delta = program.position - gang.programLast
            gang.programLast = program.position
            if (!Ui.gangMonitors || gang.moving || session.sourcePath === "" || delta === 0)
                return
            gang.moving = true
            source.seek(Math.max(0, Math.min(source.duration - 1, source.position + delta)))
            gang.sourceLast = source.position
            gang.moving = false
        }
    }
    Connections {
        target: source
        function onPositionChanged() {
            const delta = source.position - gang.sourceLast
            gang.sourceLast = source.position
            if (!Ui.gangMonitors || gang.moving || delta === 0)
                return
            gang.moving = true
            program.seek(Math.max(0, Math.min(Math.max(0, timeline.duration - 1), program.position + delta)))
            gang.programLast = program.position
            gang.moving = false
        }
    }
    Loader { id: createCaptionsLoader; active: scripted; sourceComponent: Component { CreateCaptionsDialog {} } }
    readonly property var createCaptionsDialog: createCaptionsLoader.item
    Loader { id: replaceFontsLoader; active: scripted; sourceComponent: Component { ReplaceFontsDialog {} } }
    readonly property var replaceFontsDialog: replaceFontsLoader.item
    SavePresetDialog { id: savePresetDialog }
    RemoveAttributesDialog { id: removeAttributesDialog }
    PasteAttributesDialog { id: pasteAttributesDialog }
    Loader { id: alignScriptLoader; active: scripted; sourceComponent: Component { AlignScriptDialog {} } }
    readonly property var alignScriptDialog: alignScriptLoader.item
    PropertiesDialog { id: propertiesDialog }
    Loader { id: aboutLoader; active: scripted; sourceComponent: Component { AboutDialog {} } }
    readonly property var aboutDialog: aboutLoader.item
    AudioGainDialog { id: audioGainDialog }
    VoiceOverRecorder { id: voiceOverRecorder }
    VoiceOverSettingsDialog { id: voiceOverSettings; transientParent: win }
    TransitionDialog { id: transitionDialog; transientParent: win }
    LinkMediaDialog { id: linkDialog }
    Connections {
        target: project
        // Opening a project with missing files asks to link them, as Premiere does.
        function onOpened(path) {
            // Import Workspace from Projects: the layout it was saved with comes along.
            if (prefs.workspaceFromProjects === true && Ui.adoptProjectWorkspace(mediaPool.viewState("workspace")))
                win.applySizes()
            if (mediaPool.offlinePaths().length > 0)
                linkDialog.open()
            // Clips linked to a compositor pick up renders made while closed.
            clipOps.watchCompositorLinks()
            // Obsolete Audio Effects: Premiere offers to swap them for the
            // current ones on opening.
            const obsolete = timeline.obsoleteAudioEffects()
            if (obsolete > 0)
                obsoleteAudioDialog.ask(qsTr("Obsolete Audio Effects"),
                    qsTr("This project uses %n obsolete audio effect(s). Replace them with the current versions? Their settings carry over.", "", obsolete),
                    qsTr("Replace"), () => toast.show(qsTr("Replaced %n obsolete audio effect(s).", "", timeline.replaceObsoleteAudioEffects())),
                    qsTr("Keep"), () => {})
            // Effects this version doesn't have render as nothing: say so.
            const missing = timeline.missingEffects()
            if (missing.count > 0)
                toast.show(qsTr("%n effect(s) in this project won't render: %1. Their settings are kept.", "", missing.count)
                           .arg(missing.names.join(", ")))
        }
    }
    PromptDialog { id: prompt }
    Loader { id: newCaptionsLoader; active: scripted; sourceComponent: Component { NewCaptionsDialog {} } }
    readonly property var newCaptionsDialog: newCaptionsLoader.item
    ConfirmDialog { id: obsoleteAudioDialog }
    FxDashboard { id: fxDashboard; objectName: "fxDashboard" }
    MarkerDialog { id: markerDialog }
    InterpretDialog { id: interpretDialog }
    ImportLayeredDialog { id: importLayeredDialog }
    // F1: the manual bundled with the app (it works offline), with the
    // online copy a click away.
    PDialog {
        id: helpDialog
        objectName: "helpDialog"
        title: qsTr("A1Edit Help")
        width: Math.min(760, win.width - 80)
        bodyHeight: Math.min(560, win.height - 200)
        property string manual: ""
        onAboutToShow: if (manual === "") manual = prefs.bundledText(":/help/README.md")
        ScrollView {
            anchors.fill: parent
            clip: true
            Text {
                objectName: "helpText"
                width: helpDialog.width - 48
                text: helpDialog.manual
                textFormat: Text.MarkdownText
                wrapMode: Text.WordWrap
                color: Style.text
                font.pixelSize: Style.body
                onLinkActivated: (link) => Qt.openUrlExternally(link)
            }
        }
        buttons: [
            PButton { text: qsTr("Online Version"); onClicked: Qt.openUrlExternally("https://github.com/panelab/a1edit#readme") },
            PButton { text: qsTr("Close"); primary: true; onClicked: helpDialog.close() }
        ]
    }
    ButtonEditor { id: buttonEditor }
    AddGuideDialog { id: addGuideDialog }
    EditGuidesDialog { id: editGuidesDialog }
    Connections {
        target: Ui
        function onButtonEditorRequested(monitor) { buttonEditor.openFor(monitor === "source" ? "source" : "program") }
        function onAddGuideRequested() { Ui.showPanel("program"); addGuideDialog.openFor(programPanel.guides) }
    }
    Loader { id: multicamLoader; active: scripted; sourceComponent: Component { MulticamDialog {} } }
    readonly property var multicamDialog: multicamLoader.item
    // Menus, project panel and workspaces
    Loader { id: clipSyncLoader; active: scripted; sourceComponent: Component { ClipSyncDialog {} } }
    readonly property var clipSyncDialog: clipSyncLoader.item
    Loader { id: sceneDetectLoader; active: scripted; sourceComponent: Component { SceneDetectDialog {} } }
    readonly property var sceneDetectDialog: sceneDetectLoader.item
    AudioProcessDialog { id: audioProcessDialog }
    Loader { id: sequenceToolsLoader; active: scripted; sourceComponent: Component { SequenceToolsDialog {} } }
    readonly property var sequenceToolsDialog: sequenceToolsLoader.item
    EditSubclipDialog { id: editSubclipDialog }
    Loader { id: automateLoader; active: scripted; sourceComponent: Component { AutomateDialog {} } }
    readonly property var automateDialog: automateLoader.item
    Loader { id: deleteOptionsLoader; active: scripted; sourceComponent: Component { DeleteOptionsDialog {} } }
    readonly property var deleteOptionsDialog: deleteOptionsLoader.item
    Loader { id: editWorkspacesLoader; active: scripted; sourceComponent: Component { EditWorkspacesDialog {} } }
    readonly property var editWorkspacesDialog: editWorkspacesLoader.item
    // The mode tab's workspace menu: the mode's own workspaces, then
    // Reset, Save Changes, Save as New and Edit Workspaces. One shared menu;
    // its list is read only while it is open.
    PMenu {
        id: modeWorkspaceMenu
        objectName: "modeWorkspaceMenu"
        readonly property var list: opened ? Ui.modeWorkspaces(Ui.workspaceMode) : []
        Instantiator {
            model: modeWorkspaceMenu.list
            onObjectAdded: (index, object) => modeWorkspaceMenu.insertItem(index, object)
            onObjectRemoved: (index, object) => modeWorkspaceMenu.removeItem(object)
            delegate: PMenuItem {
                required property var modelData
                objectName: "modeWorkspace_" + modelData.id
                text: modelData.name
                checkable: true
                bullet: true
                checked: Ui.workspace === modelData.id
                onTriggered: win.switchWorkspace(modelData.id)
            }
        }
        PMenuSeparator {}
        Cmd { objectName: "modeWorkspaceReset"; command: "workspace.reset" }
        Cmd { objectName: "modeWorkspaceSave"; command: "workspace.saveChanges" }
        Cmd { command: "workspace.saveAs" }
        Cmd { command: "workspace.edit" }
    }
    OfflineFileDialog { id: offlineFileDialog }
    VideoOutputWindow { id: videoOutput; monitor: programPanel }
    TrackFxEditor { id: trackFxEditor; transientParent: win }
    Connections {
        target: session
        function onSourceChanged() {
            const path = session.sourcePath
            if (path !== "")
                Ui.recentSources = [path].concat(Ui.recentSources.filter(p => p !== path)).slice(0, 12)
        }
    }
    // A project item that leaves the pool leaves the recent sources too.
    Connections {
        target: mediaPool
        function onCountChanged() { Ui.recentSources = Ui.recentSources.filter(p => p.includes("://") || mediaPool.get(p).path !== undefined) }
    }
    Connections { target: Ui; function onTrackFxRequested(track, slot) { trackFxEditor.show(track, slot) } }
    Connections { target: Ui; function onClipFxRequested(clipId, index) { trackFxEditor.showClip(clipId, index) } }
    Connections { target: Ui; function onMarkerEditRequested(frame) { markerDialog.openFor(frame) } }
    Connections { target: Ui; function onClipMarkerEditRequested(clipId, frame) { markerDialog.openForClip(clipId, frame) } }
    ConfirmDialog { id: confirm }
    // Linux updates (macOS and Windows show Sparkle's windows): a newer
    // AppImage is offered, downloaded, checked and swapped in; a .deb or a
    // source build gets the release page.
    Connections {
        target: updater
        function onUpdateFound(userAsked) {
            if (updater.state === "available")
                updateDialog.open()
            else if (userAsked && updater.state === "current")
                confirm.inform(qsTr("Check for Updates"), qsTr("A1Edit %1 is the newest version.").arg(Qt.application.version))
            else if (userAsked && updater.state === "error")
                confirm.inform(qsTr("Check for Updates"), updater.error)
        }
        function onQuitRequested() { win.close() }
    }
    PDialog {
        id: updateDialog
        title: qsTr("Update A1Edit")
        width: 460
        Column {
            width: parent.width
            spacing: 10
            Text {
                width: parent.width
                text: updater.state === "ready" ? qsTr("A1Edit %1 is installed. Restart to use it.").arg(updater.latestVersion)
                    : updater.state === "downloading" ? qsTr("Downloading A1Edit %1… %2%").arg(updater.latestVersion).arg(Math.round(updater.progress * 100))
                    : updater.state === "error" ? updater.error
                    : qsTr("A1Edit %1 is available; you have %2.").arg(updater.latestVersion).arg(Qt.application.version)
                color: Style.text
                font.pixelSize: Style.body
                wrapMode: Text.Wrap
                renderType: Text.NativeRendering
            }
            Rectangle {
                visible: updater.state === "downloading"
                width: parent.width; height: 4; radius: 2
                color: Style.border
                Rectangle { width: parent.width * updater.progress; height: parent.height; radius: 2; color: Style.accent }
            }
            ScrollView {
                visible: updater.notes !== "" && updater.state === "available"
                width: parent.width
                height: Math.min(220, notesText.implicitHeight)
                clip: true
                Text {
                    id: notesText
                    width: updateDialog.width - 48
                    text: updater.notes
                    textFormat: Text.RichText
                    color: Style.textDim
                    font.pixelSize: Style.body
                    wrapMode: Text.Wrap
                    onLinkActivated: (link) => Qt.openUrlExternally(link)
                }
            }
        }
        buttons: [
            PButton { visible: updater.state === "available"; text: qsTr("Skip This Version"); onClicked: { updater.skipVersion(); updateDialog.close() } },
            PButton { visible: updater.state === "downloading"; text: qsTr("Cancel"); onClicked: updater.cancel() },
            PButton { visible: updater.state !== "downloading"; text: updater.state === "ready" ? qsTr("Later") : qsTr("Not Now"); onClicked: updateDialog.close() },
            PButton {
                visible: updater.state === "available" || updater.state === "error" || updater.state === "ready"
                primary: true
                text: updater.state === "ready" ? qsTr("Restart") : updater.canInstall ? qsTr("Install") : qsTr("Download")
                onClicked: {
                    if (updater.state === "ready")
                        updater.restart()
                    else if (updater.canInstall)
                        updater.install()
                    else {
                        updater.openReleasePage()
                        updateDialog.close()
                    }
                }
            }
        ]
    }
    // A first start after an install or a driver update: the GPU driver
    // compiles the monitors' shaders, seconds during which nothing else can
    // draw. Said before it starts, so the window doesn't look frozen.
    Rectangle {
        objectName: "gpuPreparingNote"
        parent: Overlay.overlay
        visible: prefs.gpuPreparing
        anchors.horizontalCenter: parent ? parent.horizontalCenter : undefined
        anchors.bottom: parent ? parent.bottom : undefined
        anchors.bottomMargin: 48
        width: gpuPreparingLabel.implicitWidth + 32
        height: 36
        radius: 8
        z: 999
        color: Style.panel
        border.color: Style.border
        Text {
            id: gpuPreparingLabel
            anchors.centerIn: parent
            text: qsTr("Preparing the GPU. The first start after an install or a driver update takes a little longer.")
            color: Style.text
            font.pixelSize: Style.body
            renderType: Text.NativeRendering
        }
    }
    // A project opening on a worker: what it is doing, over the window, so
    // a big project on a slow disk doesn't look like a frozen A1Edit.
    // Cancel (or Escape) aborts in-flight probes and returns control at once.
    Shortcut {
        sequence: StandardKey.Cancel
        enabled: project.opening
        onActivated: project.cancelOpen()
    }
    Rectangle {
        objectName: "openingOverlay"
        parent: Overlay.overlay
        anchors.fill: parent
        visible: project.opening
        color: Qt.rgba(0, 0, 0, 0.45)
        z: 1000
        MouseArea { anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.AllButtons; onWheel: (wheel) => wheel.accepted = true }
        Rectangle {
            anchors.centerIn: parent
            width: Math.max(300, openingLabel.implicitWidth + 48)
            height: 114
            radius: 8
            color: Style.panel
            border.color: Style.border
            Column {
                anchors.centerIn: parent
                spacing: 12
                Text {
                    id: openingLabel
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: project.openTotal > 0 ? qsTr("Opening project: %1 of %2 media").arg(project.openDone).arg(project.openTotal)
                                                : qsTr("Opening project…")
                    color: Style.text
                    font.pixelSize: Style.body
                    renderType: Text.NativeRendering
                }
                Rectangle {
                    id: openingBar
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: 240; height: 4; radius: 2
                    color: Style.border
                    clip: true
                    Rectangle {
                        height: parent.height; radius: 2
                        color: Style.accent
                        visible: project.openTotal > 0
                        width: project.openTotal > 0 ? parent.width * project.openDone / project.openTotal : 0
                    }
                    Rectangle {
                        id: openingPulse
                        height: parent.height; width: 72; radius: 2
                        color: Style.accent
                        visible: project.opening && project.openTotal === 0
                        SequentialAnimation on x {
                            running: openingPulse.visible
                            loops: Animation.Infinite
                            NumberAnimation { from: -72; to: openingBar.width; duration: 1100; easing.type: Easing.InOutQuad }
                        }
                    }
                }
                PButton {
                    objectName: "cancelOpenButton"
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: qsTr("Cancel")
                    onClicked: project.cancelOpen()
                }
            }
        }
    }
    // Agents driving this window (a1edit mcp --attach): confirm prompts and toasts.
    AgentControl {}
}
