import QtQuick

// The screen recording and workflow commands (zoom, auto zoom, effect
// bypass, safe zones, the command palette), joined into Main.qml's command
// registry so menus, shortcuts, the keymap and the palette all reach them.
Item {
    id: screen
    required property var registry
    required property var toast
    required property var host // the main window, for dialogs
    property alias recorderDialog: recorderDialog
    property alias areaPicker: areaPickerLoader
    property alias commandPalette: paletteBox

    // The clip a zoom command works on: a selected video clip under the
    // playhead, else the first selected video clip.
    function target() {
        const ids = timeline.selection.filter(id => timeline.clipIsVideo(id))
        // Only start and length are needed: the clip's own JSON part, not
        // the full clip map with every effect and key.
        for (const id of ids) {
            const parts = timeline.clipJson(id)
            const c = parts.length > 0 ? JSON.parse(parts[0]) : null
            if (c && program.position >= c.start && program.position < c.start + c.length)
                return id
        }
        return ids.length > 0 ? ids[0] : 0
    }
    function zoomTarget() {
        const id = target()
        return id && screenTools.hasZoom(id) ? id : 0
    }

    readonly property var list: [
        { id: "file.recordScreen", label: qsTr("Record Screen..."), category: qsTr("File"), keys: [],
          enabled: () => screenRecorder.available, run: () => recorderDialog.open() },
        { id: "screen.commandPalette", label: qsTr("Command Palette..."), category: qsTr("Window"), keys: ["Ctrl+P"], run: () => paletteBox.open() },
        { id: "screen.addZoom", label: qsTr("Add Zoom at Playhead"), category: qsTr("Clip"), keys: ["Alt+Z"], enabled: () => screen.target() > 0,
          run: () => {
              const id = screen.target()
              const index = screenTools.addZoom(id, Math.round(program.position))
              if (index >= 0)
                  screenTools.editing = { clipId: id, index: index }
              else
                  screen.toast.show(qsTr("A zoom needs room on the clip under the playhead"))
          } },
        { id: "screen.editZoom", label: qsTr("Edit Zoom Under Playhead"), category: qsTr("Clip"), keys: [],
          enabled: () => screenTools.blockAt(Math.round(program.position)).clipId > 0,
          run: () => screenTools.editing = screenTools.blockAt(Math.round(program.position)) },
        { id: "screen.autoZoomClicks", label: qsTr("Auto Zoom from Clicks"), category: qsTr("Clip"), keys: [],
          enabled: () => screen.target() > 0 && screenTools.hasSidecar(screen.target()),
          run: () => {
              const n = screenTools.autoZoomFromClicks(screen.target())
              screen.toast.show(n > 0 ? qsTr("Added %n zoom(s)", "", n) : qsTr("No clicks or keys recorded for this clip"))
          } },
        { id: "screen.autoZoomMotion", label: qsTr("Auto Zoom from Motion"), category: qsTr("Clip"), keys: [],
          enabled: () => screen.target() > 0 && !screenTools.analyzing,
          run: () => { if (screenTools.autoZoomFromMotion(screen.target())) screen.toast.show(qsTr("Looking for activity in the recording")) } },
        { id: "screen.addClickSounds", label: qsTr("Add Click Sounds"), category: qsTr("Clip"), keys: [],
          enabled: () => screen.target() > 0 && screenTools.hasSidecar(screen.target()),
          run: () => {
              const n = screenTools.addClickSounds(screen.target())
              screen.toast.show(n > 0 ? qsTr("Added a click sound for %n click(s)", "", n) : qsTr("No clicks recorded for this clip"))
          } },
        { id: "screen.removeClickSounds", label: qsTr("Remove Click Sounds"), category: qsTr("Clip"), keys: [],
          enabled: () => screen.target() > 0 && screenTools.hasClickSounds(screen.target()),
          run: () => screenTools.removeClickSounds(screen.target()) },
        // Off unless asked for: a voice-over recording rarely wants clicks.
        { id: "screen.lookClickSounds", label: qsTr("Screen Recording Look Adds Click Sounds"), category: qsTr("Clip"), keys: [],
          checked: () => prefs.screenLookClickSounds === true,
          run: () => prefs.set("screenLookClickSounds", prefs.screenLookClickSounds !== true) },
        { id: "screen.recordingLook", label: qsTr("Apply Screen Recording Look"), category: qsTr("Clip"), keys: [],
          enabled: () => screen.target() > 0,
          run: () => {
              const id = screen.target()
              timeline.beginGesture()
              timeline.addEffect([id], "screenCanvas")
              if (screenTools.hasSidecar(id)) {
                  timeline.addEffect([id], "cursorFx")
                  screenTools.autoZoomFromClicks(id)
                  if (prefs.screenLookClickSounds === true)
                      screenTools.addClickSounds(id)
              }
              timeline.endGesture()
              if (!screenTools.hasSidecar(id))
                  screenTools.autoZoomFromMotion(id)
          } },
        { id: "screen.bypassEffects", label: qsTr("Bypass All Effects"), category: qsTr("Clip"), keys: ["Ctrl+Alt+B"],
          enabled: () => timeline.selection.length > 0,
          run: () => {
              screenTools.toggleStackBypass(timeline.selection)
              screen.toast.show(screenTools.stackBypassed(timeline.selection[0]) ? qsTr("Effects bypassed") : qsTr("Effects restored"))
          } },
        { id: "view.safeZoneOff", label: qsTr("Safe Zones: None"), category: qsTr("View"), keys: [], checked: () => !prefs.screenSafeZone, run: () => prefs.set("screenSafeZone", "") },
        { id: "view.safeZoneShorts", label: qsTr("Safe Zones: YouTube Shorts"), category: qsTr("View"), keys: [], checked: () => prefs.screenSafeZone === "shorts", run: () => prefs.set("screenSafeZone", "shorts") },
        { id: "view.safeZoneReels", label: qsTr("Safe Zones: Instagram Reels"), category: qsTr("View"), keys: [], checked: () => prefs.screenSafeZone === "reels", run: () => prefs.set("screenSafeZone", "reels") },
        { id: "view.safeZoneTiktok", label: qsTr("Safe Zones: TikTok"), category: qsTr("View"), keys: [], checked: () => prefs.screenSafeZone === "tiktok", run: () => prefs.set("screenSafeZone", "tiktok") }
    ]

    // A zoom being edited ends when its clip goes away.
    Connections {
        target: screenTools
        function onChanged() {
            const e = screenTools.editing
            if (e.clipId > 0 && !screenTools.hasZoom(e.clipId))
                screenTools.editing = { clipId: 0, index: -1 }
        }
    }
    Connections {
        target: screenTools
        function onAutoZoomDone(clipId, count) {
            screen.toast.show(count > 0 ? qsTr("Added %n zoom(s)", "", count) : qsTr("Found nothing to zoom on"))
        }
    }

    RecorderDialog {
        id: recorderDialog
        transientParent: screen.host
    }

    // Record Screen's area picker, only while it is asked for.
    Loader {
        id: areaPickerLoader
        objectName: "areaPickerLoader"
        active: screenRecorder.state === "area"
        sourceComponent: AreaPicker {}
    }

    CommandPalette {
        id: paletteBox
        objectName: "commandPalette"
        registry: screen.registry
    }
}
