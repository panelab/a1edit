import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import A1Edit

// The Audio Track Mixer, laid out as Premiere's: per track, five effect
// insert slots, the output, a pan knob, the automation mode, Mute, Solo and
// clear automation, then the fader with its dB scale beside a calibrated
// meter, and the track's name. The Mix strip ends the row. As the Audio
// Clip Mixer (clipMixer), each strip works on the clip under the playhead.
Item {
    id: mixer
    property bool clipMixer: false
    // The panel menu's Show Audio Time Units: its times in audio units.
    readonly property bool audioUnits: prefs[clipMixer ? "clipMixerAudioUnits" : "mixerAudioUnits"] === true
    function timeText(frame) { return audioUnits ? timeline.audioTimecode(frame) : timeline.timecode(frame) }
    property bool showEffects: true
    // The right-click menu of the strips' background.
    readonly property alias contextMenu: mixerMenu
    // The effect slots' one menu (for scripts).
    readonly property alias slotMenu: slotMenu
    // Show/Hide Tracks hides strips (not sound) in the track mixer.
    readonly property var hiddenKeys: clipMixer ? [] : Array.from(prefs.audioMixerHidden || [])
    function shown(label) { return !hiddenKeys.includes(timeline.activeSequence + ":" + label) }
    readonly property var audioTracks: timeline.tracks.filter(t => !t.video && shown("track" + t.uid))
    readonly property var submixStrips: clipMixer ? [] : timeline.submixes.filter(s => shown(s.label))
    // Dynamic insert slot count: starts at 5, and automatically reveals the
    // next free slot (up to 16) whenever any track fills its last slot.
    readonly property int insertSlotCount: {
        let highest = 0
        for (const t of audioTracks)
            highest = Math.max(highest, t.effectCount || 0)
        for (const s of submixStrips)
            highest = Math.max(highest, s.effectCount || 0)
        return Math.max(5, Math.min(16, highest + 1))
    }
    readonly property int visibleInsertRows: Math.min(8, insertSlotCount)
    // Meter Input(s) Only: the track meters show the recording input.
    readonly property bool meterInputs: !clipMixer && prefs.audioMeterInputs === true
    Binding { target: voiceOver; property: "metering"; value: mixer.meterInputs && mixer.visible; when: !mixer.clipMixer }

    // ---- Values that follow the playhead ------------------------------------------
    property var values: ({})     // track index -> {volume, pan, automated}
    // The sequence's mix: 5.1 gives standard tracks the surround panner;
    // Multichannel lets Adaptive tracks route to its channels.
    readonly property string mixType: (timeline.sequenceSettings || {}).audioMix || "stereo"
    readonly property int mixChannels: mixType === "5.1" ? 6 : mixType === "multichannel" ? Math.max(2, (timeline.sequenceSettings || {}).audioChannels || 2) : 2
    // The Mix's channel names (Sequence Settings > Channel Layout): L R C
    // LFE Ls Rs for 5.1, W Y Z X for Ambisonics, a custom layout's own.
    // A stereo Mix's outputs stay numbered, as before.
    readonly property var mixNames: {
        const names = mixChannels > 2 ? Array.from((timeline.sequenceSettings || {}).channelNames || []) : []
        for (let i = names.length; i < mixChannels; ++i)
            names.push(String(i + 1))
        return names
    }
    property var clipsHere: ({})  // track index -> clip map (clip mixer)
    // Hidden, the mixer only notes it's behind and catches up when shown.
    property bool stale: false
    onVisibleChanged: {
        if (visible)
            everShown = true
        if (visible && stale)
            refresh()
    }
    // The strips are made the first time the mixer shows: hidden, it would
    // build a strip (with its menus) per track at startup for nothing.
    property bool everShown: visible
    // Once it shows, the slot menu's effect submenus are made while idle.
    onEverShownChanged: queueSlotMenu()
    property bool slotMenuQueued: false
    function queueSlotMenu() {
        if (!everShown || clipMixer || slotMenuQueued)
            return
        slotMenuQueued = true
        for (let i = 0; i < categories.length; ++i)
            Ui.whenIdle(() => slotMenu.buildNext())
    }
    // Keyed by track, so a mute, a fader move or a new track updates the
    // strips in place instead of rebuilding every one.
    KeyedListModel { id: trackStripModel; keyProperty: "index"; values: mixer.everShown ? mixer.audioTracks : [] }
    KeyedListModel { id: submixStripModel; keyProperty: "index"; values: mixer.everShown ? mixer.submixStrips : [] }
    function refresh() {
        if (!visible) {
            stale = true
            return
        }
        stale = false
        const next = {}
        for (const v of timeline.trackValues(program.position))
            next[v.index] = v
        // The Mix track, as track -2.
        next[-2] = { index: -2, volume: timeline.masterVolumeAt(program.position), pan: 0,
                     automated: timeline.masterAutomationKeys().length > 0, automation: timeline.masterAutomation(),
                     safe: timeline.trackSafe(-2, "volume") ? ["volume"] : [] }
        values = next
        if (clipMixer) {
            // While only the playhead moves, a track whose clip is the same
            // keeps its map (and its strip's bindings don't re-run); after
            // an edit, or a different clip, it's fetched again.
            const clips = {}
            let changed = edited
            for (const t of audioTracks) {
                const id = timeline.clipAt(t.index, program.position)
                const old = clipsHere[t.index]
                if (!edited && (old ? old.clipId === id : !id)) {
                    clips[t.index] = old || null
                    continue
                }
                clips[t.index] = id ? timeline.clip(id, program.position) : null
                changed = true
            }
            if (changed || Object.keys(clips).length !== Object.keys(clipsHere).length)
                clipsHere = clips
        }
        edited = false
    }
    property bool edited: true
    function paramOf(clip, type, key, fallback) {
        const fx = clip && clip.effects ? clip.effects.find(e => e.type === type) : null
        const p = fx ? fx.params.find(q => q.key === key) : null
        return p ? p.value : fallback
    }
    // The clip mixer's panel menu > Write Keyframes: its faders, knobs and
    // Mute key the clip at the playhead instead of setting one value.
    readonly property bool writeKeys: clipMixer && prefs.clipMixerWriteKeys === true
    function setClipParam(clip, type, key, value) {
        const fx = clip && clip.effects ? clip.effects.find(e => e.type === type) : null
        if (!fx)
            return
        const p = fx.params.find(q => q.key === key)
        if (writeKeys && p && !p.animated)
            timeline.toggleKey(clip.clipId, fx.index, key, program.position)
        timeline.setParam(clip.clipId, fx.index, key, value, program.position)
    }
    Component.onCompleted: { refresh(); queueSlotMenu() }
    // The one chip an insert drags as between mixer slots.
    Rectangle {
        id: fxDrag
        objectName: "mixerFxDrag"
        property int fromTrack: -1
        property int fromSlot: -1
        property bool copy: false
        property alias text: fxDragText.text
        visible: Drag.active
        z: 1000
        height: 18
        radius: 3
        color: Style.gray(0.2)
        border.color: Style.accent
        opacity: 0.9
        Drag.keys: ["a1edit/mixer-fx"]
        Drag.hotSpot.x: width / 2
        Drag.hotSpot.y: height / 2
        Text { id: fxDragText; x: 8; anchors.verticalCenter: parent.verticalCenter; width: parent.width - 12; color: Style.strong; font.pixelSize: Style.small; elide: Text.ElideRight }
    }
    onClipMixerChanged: refresh()
    // Edits come once per pointer move during a fader drag or Write
    // playback: refresh once per timer tick, not once per edit.
    Connections {
        target: timeline
        function onChanged() { mixer.edited = true; if (!refreshTimer.running) refreshTimer.start() }
        function onTracksChanged() { mixer.edited = true; if (mixer.visible) mixer.refresh(); else mixer.stale = true }
    }
    Connections {
        target: program
        function onPositionChanged() { if (mixer.visible && !refreshTimer.running) refreshTimer.start() }
    }
    Timer { id: refreshTimer; interval: program.playing ? 60 : 30; onTriggered: mixer.refresh() }

    // The audio effects, grouped by Premiere's categories, for the slot menus.
    // Less the ones turned off in the Audio Plug-in Manager.
    readonly property var catalog: { timeline.pluginRevision; const off = Array.from(prefs.audioDisabledEffects || []); return timeline.audioEffectCatalog().filter(e => !off.includes(e.type)) }
    readonly property var categories: {
        const order = ["Amplitude and Compression", "Delay and Echo", "Filter and EQ", "Modulation",
                       "Noise Reduction/Restoration", "Reverb", "Special", "Stereo Imagery", "Time and Pitch"]
        const found = order.filter(c => catalog.some(e => e.category === c))
        for (const e of catalog)
            if (!found.includes(e.category))
                found.push(e.category)
        return found
    }

    // dB to fader travel: Premiere's fader runs +15 to -∞ with most of its
    // length between +6 and -30.
    readonly property var faderPoints: [[15, 0], [6, 0.13], [0, 0.25], [-6, 0.37], [-12, 0.5], [-20, 0.63], [-30, 0.76], [-45, 0.88], [-60, 0.97], [-96, 1]]
    function faderPosition(value) {
        if (value >= 15)
            return 0
        for (let i = 1; i < faderPoints.length; ++i)
            if (value >= faderPoints[i][0]) {
                const a = faderPoints[i - 1], b = faderPoints[i]
                return a[1] + (b[1] - a[1]) * (a[0] - value) / (a[0] - b[0])
            }
        return 1
    }
    function faderValue(position) {
        for (let i = 1; i < faderPoints.length; ++i)
            if (position <= faderPoints[i][1]) {
                const a = faderPoints[i - 1], b = faderPoints[i]
                return a[0] + (b[0] - a[0]) * (position - a[1]) / (b[1] - a[1])
            }
        return -96
    }
    function meterPosition(dbValue) { return Math.max(0, Math.min(1, -dbValue / 60)) }

    component Meter: Rectangle {
        id: meterBar
        property real level   // linear peak
        property real rms: -1 // linear RMS, drawn as a brighter core with Show RMS; -1 none
        property real held: -90
        readonly property real dbLevel: level <= 0.000001 ? -90 : 20 * Math.log10(level)
        width: 6
        color: Style.meterWell
        onDbLevelChanged: if (dbLevel > held || !holdTimer.running) { held = dbLevel; holdTimer.restart() }
        Timer { id: holdTimer; interval: 1200 }
        Item {
            anchors.bottom: parent.bottom
            width: parent.width
            height: parent.height * (1 - mixer.meterPosition(meterBar.dbLevel))
            clip: true
            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: meterBar.height
                gradient: Gradient {
                    GradientStop { position: 0.0; color: Style.meterHot }
                    GradientStop { position: 0.05; color: Style.meterWarm }
                    GradientStop { position: 0.2; color: Style.meterOk }
                    GradientStop { position: 1.0; color: Style.meterLow }
                }
            }
        }
        Rectangle {
            objectName: "mixerMeterRms"
            visible: meterBar.rms >= 0 && prefs.meterRms === true
            anchors.bottom: parent.bottom
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.max(2, parent.width - 2)
            height: parent.height * (1 - mixer.meterPosition(meterBar.rms <= 0.000001 ? -90 : 20 * Math.log10(meterBar.rms)))
            color: Qt.rgba(1, 1, 1, 0.45)
        }
        // Peak hold.
        Rectangle {
            visible: meterBar.held > -60
            y: parent.height * mixer.meterPosition(meterBar.held)
            width: parent.width
            height: 1
            color: meterBar.held > -1 ? Style.meterHot : Style.meterWarm
        }
    }

    component Bracket: Item {
        property string glyph
        width: 18
        Rectangle { x: 9; width: 1; height: parent.height / 2 - 9; color: Style.textDim }
        Rectangle { x: 9; y: parent.height / 2 + 9; width: 1; height: parent.height / 2 - 9; color: Style.textDim }
        Rectangle { x: 9; y: parent.height - 1; width: 4; height: 1; color: Style.textDim }
        Icon { anchors.centerIn: parent; name: parent.glyph; size: 14; color: Style.text }
    }

    // Pan knob: drag up or down to turn; double-click to center.
    // The 5.1 panner: a puck on a square, left/right across and front/rear
    // up and down, with the share sent to the center and the LFE level.
    component SurroundPad: Item {
        id: pad
        property real panX: 0
        property real panY: 100
        property real center: 0
        property real lfe: -96
        signal movedTo(real x, real y)
        signal centerEdited(real value)
        signal lfeEdited(real value)
        width: 80
        height: 56
        Rectangle {
            id: square
            objectName: "surroundPad"
            width: 44; height: 44
            y: 2
            color: Style.field
            border.color: Style.line
            radius: 3
            // Speakers: L, C, R across the front, Ls and Rs at the back.
            Repeater {
                model: [[0, 0], [0.5, 0], [1, 0], [0, 1], [1, 1]]
                delegate: Rectangle {
                    required property var modelData
                    width: 4; height: 4; radius: 2
                    color: Style.textFaint
                    x: modelData[0] * (square.width - 4); y: modelData[1] * (square.height - 4)
                }
            }
            Rectangle {
                width: 9; height: 9; radius: 4.5
                color: Style.accent
                x: (pad.panX + 100) / 200 * (square.width - 9)
                y: (100 - pad.panY) / 200 * (square.height - 9)
            }
            MouseArea {
                anchors.fill: parent
                preventStealing: true
                cursorShape: Qt.CrossCursor
                function emitAt(e) {
                    const x = Math.round(Math.max(-100, Math.min(100, e.x / width * 200 - 100)))
                    const y = Math.round(Math.max(-100, Math.min(100, 100 - e.y / height * 200)))
                    pad.movedTo(x, y)
                }
                onPressed: (e) => emitAt(e)
                onPositionChanged: (e) => emitAt(e)
                onDoubleClicked: pad.movedTo(0, 100)
            }
        }
        Column {
            x: 48
            y: 0
            spacing: 2
            Text { text: qsTr("C"); color: Style.textDim; font.pixelSize: Math.max(9, Style.small - 2) }
            HotNumber {
                objectName: "surroundCenter"
                width: 32
                value: pad.center; from: 0; to: 100; decimals: 0; suffix: "%"
                onEdited: (v) => pad.centerEdited(v)
            }
            Text { text: qsTr("LFE"); color: Style.textDim; font.pixelSize: Math.max(9, Style.small - 2) }
            HotNumber {
                objectName: "surroundLfe"
                width: 32
                value: pad.lfe; from: -96; to: 15; decimals: 0
                onEdited: (v) => pad.lfeEdited(v)
            }
        }
    }

    component PanKnob: Item {
        id: knob
        property real value
        property bool safe: false      // Safe During Write: drawn in amber
        signal edited(real value)
        signal contextMenu()
        width: 52
        height: 56
        Canvas {
            id: dial
            width: 38
            height: 38
            anchors.horizontalCenter: parent.horizontalCenter
            property real v: knob.value
            onVChanged: requestPaint()
            property bool safe: knob.safe
            onSafeChanged: requestPaint()
            // A theme switch repaints it in the new colours.
            property color themeInk: Style.strong
            onThemeInkChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                const c = width / 2, r = width / 2 - 3
                ctx.lineWidth = 2
                ctx.strokeStyle = Style.textDim
                ctx.beginPath()
                ctx.arc(c, c, r, 0, Math.PI * 2)
                ctx.stroke()
                if (Math.abs(v) > 0.5) {
                    ctx.strokeStyle = knob.safe ? "#d99a22" : Style.accent
                    ctx.lineWidth = 3
                    ctx.beginPath()
                    const start = -Math.PI / 2, end = start + v / 100 * Math.PI * 0.75
                    ctx.arc(c, c, r, Math.min(start, end), Math.max(start, end))
                    ctx.stroke()
                }
                const angle = -Math.PI / 2 + v / 100 * Math.PI * 0.75
                ctx.strokeStyle = Style.strong
                ctx.lineWidth = 2
                ctx.beginPath()
                ctx.moveTo(c + Math.cos(angle) * r * 0.15, c + Math.sin(angle) * r * 0.15)
                ctx.lineTo(c + Math.cos(angle) * r, c + Math.sin(angle) * r)
                ctx.stroke()
            }
            MouseArea {
                anchors.fill: parent
                preventStealing: true
                cursorShape: Qt.SizeVerCursor
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                property real startY
                property real startValue
                onPressed: (e) => { if (e.button === Qt.RightButton) { knob.contextMenu(); return } startY = e.y; startValue = knob.value }
                // Shift: a tenth of the travel (re-anchored when it changes).
                property bool fine: false
                onPositionChanged: (e) => {
                    if (!(pressedButtons & Qt.LeftButton))
                        return
                    const nowFine = (e.modifiers & Qt.ShiftModifier) !== 0
                    if (nowFine !== fine) { startY = e.y; startValue = knob.value; fine = nowFine }
                    knob.edited(Math.max(-100, Math.min(100, Math.round((startValue + (startY - e.y) * (fine ? 0.1 : 1)) * 10) / 10)))
                }
                onDoubleClicked: (e) => { if (e.button === Qt.LeftButton) knob.edited(0) }
                // Scaled by the wheel's travel; a sideways swipe goes on to the strips.
                property real wheelRest: 0
                onWheel: (w) => {
                    if (Math.abs(w.angleDelta.x) > Math.abs(w.angleDelta.y) || w.angleDelta.y === 0) { w.accepted = false; return }
                    wheelRest += w.angleDelta.y
                    const steps = wheelRest > 0 ? Math.floor(wheelRest / 120) : Math.ceil(wheelRest / 120)
                    if (steps !== 0) {
                        wheelRest -= steps * 120
                        knob.edited(Math.max(-100, Math.min(100, knob.value + steps * 5)))
                    }
                }
            }
        }
        Text { x: 0; y: 26; text: qsTr("L"); color: Style.textDim; font.pixelSize: Math.max(9, Style.small - 2) }
        Text { x: knob.width - 6; y: 26; text: qsTr("R"); color: Style.textDim; font.pixelSize: Math.max(9, Style.small - 2) }
        HotNumber {
            anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom }
            value: knob.value
            from: -100
            to: 100
            decimals: 1
            onEdited: (v) => knob.edited(v)
        }
    }

    // Fader with Premiere's scale on its left and the meter, with its own
    // scale, on its right.
    component Fader: Item {
        id: faderItem
        property real value
        property real levelLeft
        property real levelRight
        property real rmsLeft: -1
        property real rmsRight: -1
        property bool safe: false      // Safe During Write: an amber cap
        // The Mix strip in a 5.1 sequence: six thin meters (L R C LFE Ls Rs).
        property var channelLevels: []
        signal moved(real db)
        signal held(bool down)
        signal contextMenu()
        implicitWidth: 78
        Text { x: 2; y: 0; text: "dB"; color: Style.textFaint; font.pixelSize: Math.max(8, Style.small - 3) }
        Repeater {
            // Premiere's full scale when there's room, its main marks when not.
            model: faderItem.height > 330 ? [15, 11, 8, 6, 4, 2, 0, -2, -4, -7, -10, -13, -16, -19, -22, -28, -37]
                                          : [15, 6, 0, -6, -12, -20, -30, -45]
            Text {
                required property real modelData
                x: 2
                y: faderTrack.y + faderTrack.height * mixer.faderPosition(modelData) - 5
                text: modelData
                color: Style.textFaint
                font.pixelSize: Math.max(8, Style.small - 3)
            }
        }
        Rectangle {
            id: faderTrack
            x: 26
            y: 18
            width: 3
            height: faderItem.height - 24
            color: Style.gray(0.17)
            Rectangle { x: -4; y: parent.height * mixer.faderPosition(0); width: 11; height: 1; color: Style.textDim }
        }
        Rectangle {
            x: faderTrack.x - 9
            y: faderTrack.y + faderTrack.height * mixer.faderPosition(faderItem.value) - height / 2
            width: 21
            height: 13
            radius: 2
            color: drag.pressed ? "white" : faderItem.safe ? "#e3b65a" : "#cfcfcf"
            border.color: "#202020"
            Rectangle { anchors.centerIn: parent; width: 15; height: 1; color: "#555" }
        }
        MouseArea {
            id: drag
            x: faderTrack.x - 12
            y: faderTrack.y - 6
            width: 27
            height: faderTrack.height + 12
            preventStealing: true
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onPressedChanged: faderItem.held(pressed && (pressedButtons & Qt.LeftButton))
            function at(y) { return mixer.faderValue(Math.max(0, Math.min(1, (y - 6 - grab) / faderTrack.height))) }
            // Grabbing the cap keeps the value (the cap stays under the
            // pointer by its offset); a click on the track jumps there.
            property real grab: 0
            onPressed: (e) => {
                if (e.button === Qt.RightButton) {
                    faderItem.contextMenu()
                    return
                }
                const capY = 6 + faderTrack.height * mixer.faderPosition(faderItem.value)
                grab = Math.abs(e.y - capY) <= 7 ? e.y - capY : 0
                if (grab === 0)
                    faderItem.moved(Math.round(at(e.y) * 10) / 10)
                fineY = e.y
                fineDb = faderItem.value
            }
            // Shift: a tenth of the travel, from where it was when Shift went
            // down, for fine changes.
            property real fineY: 0
            property real fineDb: 0
            onPositionChanged: (e) => {
                if (!(pressedButtons & Qt.LeftButton))
                    return
                if (e.modifiers & Qt.ShiftModifier) {
                    const full = at(e.y) - at(fineY)
                    faderItem.moved(Math.round(Math.max(-96, Math.min(15, fineDb + full / 10)) * 100) / 100)
                } else {
                    fineY = e.y
                    faderItem.moved(Math.round(at(e.y) * 10) / 10)
                    fineDb = faderItem.value
                }
            }
            onDoubleClicked: (e) => { if (e.button === Qt.LeftButton) faderItem.moved(0) }
            property real wheelRest: 0
            onWheel: (w) => {
                if (Math.abs(w.angleDelta.x) > Math.abs(w.angleDelta.y) || w.angleDelta.y === 0) { w.accepted = false; return }
                wheelRest += w.angleDelta.y
                const steps = wheelRest > 0 ? Math.floor(wheelRest / 120) : Math.ceil(wheelRest / 120)
                if (steps !== 0) {
                    wheelRest -= steps * 120
                    faderItem.moved(Math.max(-96, Math.min(15, faderItem.value + steps * 0.5)))
                }
            }
        }
        Row {
            x: 44
            y: faderTrack.y
            height: faderTrack.height
            spacing: faderItem.channelLevels.length ? 1 : 2
            Meter { visible: faderItem.channelLevels.length === 0; height: parent.height; level: faderItem.levelLeft; rms: faderItem.rmsLeft }
            Meter { visible: faderItem.channelLevels.length === 0; height: parent.height; level: faderItem.levelRight; rms: faderItem.rmsRight }
            Repeater {
                objectName: "mixChannelMeters"
                model: faderItem.channelLevels.length
                Meter { required property int index; width: 2; height: parent.height; level: faderItem.channelLevels[index] || 0 }
            }
        }
        Repeater {
            model: faderItem.height > 260 ? [0, -6, -12, -18, -24, -30, -36, -42, -48, -54] : [0, -12, -24, -36, -48]
            Text {
                required property real modelData
                x: 61
                y: faderTrack.y + faderTrack.height * mixer.meterPosition(modelData) - 5
                text: modelData
                color: Style.textFaint
                font.pixelSize: Math.max(8, Style.small - 3)
            }
        }
        Text { x: 61; y: faderTrack.y + faderTrack.height + 1; text: "dB"; color: Style.textFaint; font.pixelSize: Math.max(8, Style.small - 3) }
    }

    // Premiere's small strip controls: a flat dropdown with a tiny arrow,
    // and square toggle buttons.
    // The strip's small dropdowns. `status` gives the automation pill
    // Premiere 25 draws: the mode's name and, at the right, a round badge
    // in the mode's colour (green Read, amber Latch and Touch, red Write).
    component MiniCombo: Rectangle {
        id: combo
        property var options: []      // display names
        property int current: 0
        property var statusColors: []  // per option; "" keeps the chevron
        readonly property color status: statusColors[current] || "transparent"
        readonly property bool hasStatus: !!statusColors[current]
        Accessible.role: Accessible.ComboBox
        Accessible.name: options[current] || ""
        signal picked(int index)
        implicitHeight: 20
        radius: height / 2 > 8 ? 6 : 4
        color: comboMouse.pressed ? Style.pressed : comboMouse.containsMouse ? Style.hover : Style.gray(0.16)
        border.color: comboMouse.containsMouse ? Style.gray(0.50) : Style.gray(0.36)
        // The mode's state as a small lamp before its name (green Read,
        // amber Latch/Touch, red Write), the chevron always at the end.
        Rectangle {
            id: statusDot
            visible: combo.hasStatus
            x: 7
            anchors.verticalCenter: parent.verticalCenter
            width: 6; height: 6; radius: 3
            color: combo.status
        }
        Text {
            x: combo.hasStatus ? 18 : 7
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - x - 18
            text: combo.options[combo.current] || ""
            color: comboMouse.containsMouse ? Style.strong : Style.text
            font.family: Style.font
            font.pixelSize: Style.small
            elide: Text.ElideRight
        }
        Icon {
            anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter }
            name: "chevronDown"; size: 12; color: Style.text
        }
        MouseArea { id: comboMouse; anchors.fill: parent; hoverEnabled: true; onClicked: comboMenu.popup(combo, 0, combo.height + 2) }
        // A list as narrow as the strip, as Premiere's mode menu is.
        PMenu {
            id: comboMenu
            width: Math.max(combo.width, 112)
            Repeater {
                model: combo.options
                PMenuItem {
                    required property string modelData
                    required property int index
                    text: modelData
                    implicitWidth: 112
                    checkable: true
                    checked: index === combo.current
                    onTriggered: combo.picked(index)
                }
            }
        }
    }
    component MiniToggle: Rectangle {
        id: toggle
        property string label
        property bool on: false
        property string tip
        property color onColor: Style.accent
        signal clicked()
        width: 20
        height: 18
        radius: 4
        color: on ? onColor : toggleMouse.containsMouse ? Style.hover : Style.boxFill
        border.color: on ? onColor : Style.boxEdge
        Text { anchors.centerIn: parent; text: toggle.label; color: toggle.on ? Style.inkOn(toggle.onColor) : Style.text; font.family: Style.font; font.pixelSize: Math.max(8, Style.small - 1); font.weight: Font.DemiBold }
        MouseArea { id: toggleMouse; anchors.fill: parent; hoverEnabled: true; onClicked: toggle.clicked() }
        PTip { text: toggle.tip; visible: toggleMouse.containsMouse && toggle.tip !== "" }
        opacity: enabled ? 1 : 0.45
        activeFocusOnTab: true
        Accessible.role: Accessible.Button
        Accessible.name: toggle.tip !== "" ? toggle.tip : toggle.label
        Accessible.checkable: true
        Accessible.checked: toggle.on
        Accessible.onPressAction: if (toggle.enabled) toggle.clicked()
        Keys.onSpacePressed: if (toggle.enabled) toggle.clicked()
    }

    // The effect slots' menu: one for the mixer, moved to the strip whose
    // slot asks (a menu per strip made the whole audio catalogue again for
    // each strip's first opening, 25 ms). Its effect submenus are made once,
    // a category per idle step after the mixer first shows, or all at the
    // first opening if that comes sooner.
    PMenu {
        id: slotMenu
        property Item strip: null
        readonly property var info: strip ? strip.trackInfo : ({})
        readonly property int track: strip ? strip.trackIndex : -1
        property int slot: 0
        property bool filled: false
        property var presets: []
        // Categories made so far, in mixer.categories' order.
        function buildNext() {
            if (categoryModel.count >= mixer.categories.length)
                return false
            categoryModel.append({ name: mixer.categories[categoryModel.count] })
            return true
        }
        onAboutToShow: { while (buildNext()) {} }
        ListModel { id: categoryModel }
        Connections {
            target: mixer
            // Made again (all at once) only if it had been made.
            function onCategoriesChanged() {
                const had = categoryModel.count > 0
                categoryModel.clear()
                if (had)
                    while (slotMenu.buildNext()) {}
            }
        }
        PMenuItem { enabled: slotMenu.filled; text: qsTr("Edit…"); onTriggered: Ui.openTrackFx(slotMenu.track, slotMenu.slot) }
        PMenu {
            title: qsTr("Presets")
            enabled: slotMenu.presets.length > 0
            Repeater {
                model: slotMenu.presets
                PMenuItem {
                    required property var modelData
                    text: modelData.name
                    onTriggered: timeline.setTrackEffectParams(slotMenu.track, slotMenu.slot, modelData.values, qsTr("Apply Preset"))
                }
            }
        }
        PMenuItem {
            enabled: slotMenu.filled
            text: qsTr("Bypass")
            checkable: true
            checked: slotMenu.filled && (slotMenu.info.effectsOn || [])[slotMenu.slot] === false
            onTriggered: {
                const fx = timeline.trackEffects(slotMenu.track)[slotMenu.slot]
                if (fx)
                    timeline.setTrackEffectEnabled(slotMenu.track, slotMenu.slot, !fx.enabled)
            }
        }
        PMenuItem { text: slotMenu.filled ? qsTr("Remove") : qsTr("None"); onTriggered: timeline.setTrackEffect(slotMenu.track, slotMenu.slot, "") }
        PMenuSeparator {}
        PMenuItem {
            text: qsTr("Copy Effect Chain")
            // Reactive (the JSON was read once, at creation); it's
            // serialised only when picked.
            enabled: (slotMenu.info.effectCount || 0) > 0
            onTriggered: Ui.effectChainClipboard = timeline.trackEffectsJson(slotMenu.track)
        }
        PMenuItem {
            text: qsTr("Paste Effect Chain")
            enabled: !!Ui.effectChainClipboard
            onTriggered: timeline.pasteTrackEffects(slotMenu.track, Ui.effectChainClipboard, true)
        }
        PMenuItem {
            text: qsTr("Paste Effect Chain into Free Slots")
            enabled: !!Ui.effectChainClipboard
            onTriggered: timeline.pasteTrackEffects(slotMenu.track, Ui.effectChainClipboard, false)
        }
        PMenuItem {
            text: qsTr("Paste Effect Chain to Selected Clips")
            enabled: !!Ui.effectChainClipboard && timeline.selectionCount > 0
            onTriggered: timeline.applyEffects(timeline.selection, Ui.effectChainClipboard, qsTr("Paste Effect Chain"))
        }
        PMenuItem {
            text: qsTr("Save Effect Chain as Preset…")
            enabled: (slotMenu.info.effectCount || 0) > 0
            onTriggered: {
                const track = slotMenu.track
                const suggested = (slotMenu.info.name || qsTr("Track")) + " " + qsTr("FX Chain")
                prompt.ask(qsTr("Save Track FX Preset"), suggested, (text) => {
                    if (text.trim() !== "")
                        library.saveTrackPreset(text.trim(), track)
                })
            }
        }
        PMenuSeparator {}
        // Submenus come in through insertMenu; a Repeater can't make menus.
        Instantiator {
            model: categoryModel
            onObjectAdded: (index, object) => slotMenu.insertMenu(slotMenu.count, object)
            onObjectRemoved: (index, object) => slotMenu.removeMenu(object)
            delegate: PMenu {
                id: categoryMenu
                // Instantiator hands delegates the model through
                // context properties; a required property stays
                // empty, and so did every submenu title.
                readonly property string category: model.name
                title: category
                Repeater {
                    model: mixer.catalog.filter(e => e.category === categoryMenu.category)
                    PMenuItem {
                        required property var modelData
                        text: modelData.name
                        onTriggered: {
                            const count = (slotMenu.info.effectCount || 0)
                            timeline.setTrackEffect(slotMenu.track, slotMenu.slot, modelData.type)
                            Ui.openTrackFx(slotMenu.track, Math.min(slotMenu.slot, count))
                        }
                    }
                }
            }
        }
    }

    component Strip: Rectangle {
        id: strip
        property var trackInfo: ({})
        property int trackIndex: -1
        property bool master: false
        property var clip: null
        readonly property var v: mixer.values[trackIndex] || ({ volume: master ? timeline.masterVolume : 0, pan: 0, automated: false })
        readonly property real volume: mixer.clipMixer && !master ? mixer.paramOf(clip, "volume", "level", 0) : v.volume
        readonly property real pan: mixer.clipMixer && !master ? mixer.paramOf(clip, "panner", "pan", 0) : v.pan
        readonly property string mode: (master ? v.automation : trackInfo.automation) || "read"
        // Safe During Write: automation writing leaves these alone.
        readonly property var safeIds: (master ? v.safe : trackInfo.safe) || []
        readonly property bool safeVolume: safeIds.includes("volume")
        readonly property bool safePan: safeIds.includes("pan")
        readonly property bool writing: program.playing && ["write", "latch", "touch"].includes(mode)
        readonly property bool submix: trackIndex >= 1000
        // Hidden, the meter stops following the levels.
        readonly property real level: !mixer.visible ? 0 : mixer.meterInputs && !submix && !master ? voiceOver.level
                                    : program.trackLevels[submix ? timeline.tracks.length + trackIndex - 1000 : trackIndex] || 0
        property var sends: []
        function refreshSends() { if (!master && !submix && trackIndex >= 0) sends = timeline.trackSends(trackIndex) }
        Component.onCompleted: refreshSends()
        onTrackIndexChanged: refreshSends()
        Connections { target: timeline; function onChanged() { if (strip.visible) strip.refreshSends() } }
        onVisibleChanged: if (visible) refreshSends()
        property bool touching: false
        property bool latched: false
        property real heldValue: 0
        width: 118
        color: master ? Style.panelAlt : "transparent"
        border.color: Style.line

        // Automation: Write records the whole time it plays, Latch from the
        // first touch until playback stops, Touch only while held.
        function writeVolume(dbValue) {
            if (mixer.clipMixer && !master) {
                mixer.setClipParam(clip, "volume", "level", dbValue)
                heldValue = dbValue
                if (mixer.writeKeys && program.playing && prefs.clipMixerWriteMode === "latch")
                    clipLatched = true
                return
            }
            // A safe fader that's automated keeps what was recorded.
            if (writing && safeVolume && v.automated)
                return
            if ((writing && !safeVolume) || (v.automated && mode !== "off"))
                timeline.writeTrackAutomation(trackIndex, "volume", dbValue, program.position)
            else if (master)
                timeline.setMasterVolume(dbValue)
            else
                timeline.setTrackFlag(trackIndex, "volume", dbValue)
            heldValue = dbValue
            if (mode === "latch" && program.playing)
                latched = true
        }
        function writePan(value) {
            if (mixer.clipMixer && !master) {
                mixer.setClipParam(clip, "panner", "pan", value)
                return
            }
            if (writing && safePan && v.automated)
                return
            if ((writing && !safePan) || (v.automated && mode !== "off"))
                timeline.writeTrackAutomation(trackIndex, "pan", value, program.position)
            else
                timeline.setTrackFlag(trackIndex, "pan", value)
        }
        Timer {
            interval: 66
            repeat: true
            running: !mixer.clipMixer && program.playing && !strip.touching && !strip.safeVolume
                     && (strip.mode === "write" || (strip.mode === "latch" && strip.latched))
            onTriggered: timeline.writeTrackAutomation(strip.trackIndex, "volume", strip.heldValue, program.position)
        }
        // Clip Mixer Latch: after the first move the held level keeps being
        // keyed at the playhead (on whichever clip is under it) until
        // playback stops.
        property bool clipLatched: false
        Timer {
            objectName: "clipLatchTimer"
            interval: 66
            repeat: true
            running: mixer.clipMixer && mixer.writeKeys && !strip.master && program.playing && !strip.touching && strip.clipLatched && strip.clip !== null
            onTriggered: mixer.setClipParam(strip.clip, "volume", "level", strip.heldValue)
        }
        // Clip Mixer Touch: the clip's volume keys as they were when the
        // fader was grabbed; on letting go, a key Automatch Time later puts
        // the level back to what it was there, so the curve glides home.
        property var touchKeys: null
        function clipTouchReturn() {
            const keys = touchKeys
            touchKeys = null
            if (!keys || !clip || !program.playing || prefs.clipMixerWriteMode === "latch" || !mixer.writeKeys)
                return
            const frame = program.position + Math.max(1, Math.round((prefs.audioAutomatchSeconds || 1) * timeline.fps))
            if (frame >= clip.start + clip.length)
                return
            const fx = clip.effects.find(e => e.type === "volume")
            if (!fx)
                return
            timeline.setParam(clip.clipId, fx.index, "level", Ui.keyValueAt(keys.keys, frame, keys.value), frame)
        }
        // Touch: on letting go, the fader glides back to what was recorded
        // over Preferences > Audio > Automatch Time, writing as it goes.
        property real releasedAt: 0
        property real releasedValue: 0
        onTouchingChanged: {
            if (mixer.clipMixer && !master) {
                if (touching) {
                    const fx = clip && clip.effects ? clip.effects.find(e => e.type === "volume") : null
                    const p = fx ? fx.params.find(q => q.key === "level") : null
                    touchKeys = p ? { keys: p.keys || [], value: p.value } : null
                } else {
                    clipTouchReturn()
                }
                return
            }
            if (!touching && mode === "touch" && program.playing && !master && !mixer.clipMixer && !safeVolume && prefs.audioAutomatchSeconds > 0) {
                releasedAt = Date.now()
                releasedValue = heldValue
                automatch.start()
            } else if (touching) {
                automatch.stop()
            }
        }
        Timer {
            id: automatch
            interval: 66
            repeat: true
            onTriggered: {
                const t = (Date.now() - strip.releasedAt) / (prefs.audioAutomatchSeconds * 1000)
                if (t >= 1 || !program.playing) {
                    stop()
                    return
                }
                const recorded = timeline.trackValues(program.position + 1).find(v => v.index === strip.trackIndex)
                const target = recorded ? recorded.volume : strip.releasedValue
                timeline.writeTrackAutomation(strip.trackIndex, "volume", strip.releasedValue + (target - strip.releasedValue) * t, program.position)
            }
        }
        Connections {
            target: program
            function onPlayingChanged() {
                if (!program.playing) {
                    strip.latched = false
                    strip.clipLatched = false
                    // Switch to Touch after Write: the pass is done.
                    if (strip.mode === "write" && !mixer.clipMixer && prefs.mixerTouchAfterWrite)
                        timeline.setTrackAutomation(strip.trackIndex, "touch")
                } else {
                    strip.heldValue = strip.volume
                }
            }
        }
        // Right-click a fader, pan knob or effect parameter.
        PMenu {
            id: safeMenu
            objectName: "safeMenu"
            property string paramId: "volume"
            PMenuItem {
                objectName: "safeDuringWrite"
                text: qsTr("Safe During Write")
                checkable: true
                checked: strip.safeIds.includes(safeMenu.paramId)
                onTriggered: timeline.setTrackSafe(strip.trackIndex, safeMenu.paramId, !strip.safeIds.includes(safeMenu.paramId))
            }
        }
        function safeMenuItem() { return safeMenu.itemAt(0) }
        function openSafeMenu(id) {
            if (mixer.clipMixer || (master && id !== "volume"))
                return
            safeMenu.paramId = id
            safeMenu.popup()
        }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 4
            spacing: 3

            // Effect inserts: dynamic slots (5..16, auto-growing as slots fill),
            // then the sends, in one dark well as current Premiere draws them.
            Rectangle {
                id: slotBox
                readonly property int row: 20
                readonly property int insertsHeight: mixer.visibleInsertRows * row + 4
                visible: mixer.showEffects && !mixer.clipMixer
                Layout.fillWidth: true
                Layout.preferredHeight: insertsHeight + (strip.master || strip.submix ? 0 : 2 * row + 3)
                radius: 5
                color: Style.gray(0.115)
                border.color: Style.gray(0.27)
                opacity: strip.master ? 0.4 : 1
                Flickable {
                    id: insertFlick
                    x: 2; y: 2
                    width: parent.width - 4
                    height: mixer.visibleInsertRows * slotBox.row
                    contentWidth: width
                    contentHeight: mixer.insertSlotCount * slotBox.row
                    clip: true
                    interactive: contentHeight > height
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: PScrollBar { visible: insertFlick.contentHeight > insertFlick.height }
                    Column {
                        width: insertFlick.width
                        Repeater {
                            model: mixer.insertSlotCount
                            Item {
                                id: slot
                                required property int index
                                readonly property string effect: strip.master ? "" : ((strip.trackInfo.effectNames || [])[index] || "")
                                // Bypassed inserts read struck through and faded, as in Premiere.
                                readonly property bool bypassed: slot.effect !== "" && (strip.trackInfo.effectsOn || [])[index] === false
                                objectName: "mixerInsert" + index
                                width: parent.width
                                height: slotBox.row
                                Rectangle {
                                    anchors { fill: parent; margins: 1 }
                                    radius: 3
                                    color: slotMouse.containsMouse ? Style.hover : "transparent"
                                }
                                Rectangle { visible: slot.index < mixer.insertSlotCount - 1; anchors.bottom: parent.bottom; x: 4; width: parent.width - 8; height: 1; color: Style.gray(0.19) }
                                // A filled slot's lamp: lit while it plays, dark bypassed.
                                Rectangle {
                                    visible: slot.effect !== ""
                                    x: 5
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: 6; height: 6; radius: 3
                                    color: slot.bypassed ? Style.gray(0.35) : Style.accent
                                }
                                Text {
                                    x: slot.effect !== "" ? 15 : 6
                                    anchors.verticalCenter: parent.verticalCenter
                                    width: parent.width - x - 16
                                    text: slot.effect
                                    font.strikeout: slot.bypassed
                                    opacity: slot.bypassed ? 0.55 : 1
                                    color: Style.strong
                                    font.family: Style.font
                                    font.pixelSize: Style.body - 1
                                    renderType: Text.NativeRendering
                                    elide: Text.ElideRight
                                }
                                Icon {
                                    visible: !strip.master
                                    anchors { right: parent.right; rightMargin: 3; verticalCenter: parent.verticalCenter }
                                    name: "chevronDown"
                                    size: 10
                                    color: arrowMouse.containsMouse ? Style.strong : Style.textDim
                                }
                                function openMenu() {
                                    slotMenu.strip = strip
                                    slotMenu.slot = slot.index
                                    slotMenu.filled = slot.effect !== ""
                                    const fx = slotMenu.filled ? timeline.trackEffects(strip.trackIndex)[slot.index] : null
                                    const user = fx ? ((prefs.audioUserPresets || {})[fx.type] || []).map(p => ({ name: "★ " + p.name, values: p.values })) : []
                                    slotMenu.presets = fx ? audioTap.presets(fx.type).concat(user) : []
                                    slotMenu.popup(slot, 0, slot.height)
                                }
                                // An empty slot: a click picks its effect. A filled one:
                                // double-click edits it (its window opens), the arrow
                                // or a right-click gives its menu, as in Premiere.
                                // Drop an insert dragged from another slot: it moves
                                // here (Alt copies), settings and automation with it.
                                DropArea {
                                    anchors.fill: parent
                                    keys: ["a1edit/mixer-fx"]
                                    enabled: !strip.master
                                    Rectangle { anchors.fill: parent; color: "transparent"; border.color: Style.accent; visible: parent.containsDrag; radius: 3 }
                                    onDropped: (drop) => {
                                        drop.accept()
                                        timeline.moveTrackEffect(fxDrag.fromTrack, fxDrag.fromSlot, strip.trackIndex, slot.index, fxDrag.copy)
                                    }
                                }
                                MouseArea {
                                    id: slotMouse
                                    objectName: "mixerInsertArea"
                                    anchors.fill: parent
                                    enabled: !strip.master
                                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                                    hoverEnabled: true
                                    // A filled slot drags out as a chip (the one shared chip).
                                    drag.target: slot.effect !== "" ? fxDrag : null
                                    drag.threshold: 6
                                    onPressed: (event) => {
                                        if (slot.effect === "" || event.button !== Qt.LeftButton)
                                            return
                                        const p = slot.mapToItem(mixer, 0, 0)
                                        fxDrag.x = p.x; fxDrag.y = p.y; fxDrag.width = slot.width
                                        fxDrag.text = slot.effect
                                        fxDrag.fromTrack = strip.trackIndex
                                        fxDrag.fromSlot = slot.index
                                    }
                                    drag.onActiveChanged: if (drag.active) fxDrag.Drag.active = true
                                    onReleased: (event) => {
                                        if (!fxDrag.Drag.active)
                                            return
                                        fxDrag.copy = (event.modifiers & Qt.AltModifier) !== 0
                                        fxDrag.Drag.drop()
                                        fxDrag.Drag.active = false
                                    }
                                    onCanceled: fxDrag.Drag.active = false
                                    onClicked: (event) => {
                                        if (slot.effect === "" || event.button === Qt.RightButton)
                                            slot.openMenu()
                                    }
                                    onDoubleClicked: (event) => { if (slot.effect !== "" && event.button === Qt.LeftButton) Ui.openTrackFx(strip.trackIndex, slot.index) }
                                }
                                MouseArea {
                                    id: arrowMouse
                                    enabled: !strip.master
                                    anchors { right: parent.right; top: parent.top; bottom: parent.bottom }
                                    width: 16
                                    hoverEnabled: true
                                    onClicked: slot.openMenu()
                                }
                                PTip { text: slot.effect === "" ? qsTr("Effect Selection (slot %1 of 16)").arg(slot.index + 1) : slot.bypassed ? qsTr("%1, bypassed (double-click to edit)").arg(slot.effect) : qsTr("%1 (double-click to edit)").arg(slot.effect); visible: slotMouse.containsMouse }
                            }
                        }
                    }
                }
                // The insert chain's delay, when it has one.
                Text {
                    objectName: "mixerFxLatency"
                    // In the last visible slot's corner, while that slot is free.
                    visible: !strip.master && (strip.trackInfo.fxLatencyMs || 0) >= 0.05 && !(strip.trackInfo.effectNames || [])[mixer.visibleInsertRows - 1]
                    anchors { right: parent.right; rightMargin: 18; top: parent.top; topMargin: (mixer.visibleInsertRows - 1) * slotBox.row + 2 + (slotBox.row - height) / 2 }
                    text: qsTr("%1 ms").arg(Number(strip.trackInfo.fxLatencyMs || 0).toFixed(1))
                    color: Style.textDim
                    font.pixelSize: Math.max(9, Style.small - 1)
                    renderType: Text.NativeRendering
                    PTip { text: qsTr("Delay through this track's effects (compensated in playback)"); visible: latencyMouse.containsMouse }
                    MouseArea { id: latencyMouse; anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.NoButton }
                }
                // Sends: under the inserts, as in Premiere's box.
                Rectangle {
                    visible: !strip.master && !strip.submix
                    x: 0; y: slotBox.insertsHeight - 1
                    width: parent.width; height: 1
                    color: Style.gray(0.27)
                }
                Column {
                    visible: !strip.master && !strip.submix
                    x: 2; y: slotBox.insertsHeight + 1
                    width: parent.width - 4
                    Repeater {
                        model: 2
                        Item {
                            id: sendRow
                            required property int index
                            readonly property var send: (strip.sends || [])[index] || ({ target: -1, level: 0, pre: false })
                            readonly property string targetName: send.target >= 0 && timeline.submixes[send.target] ? timeline.submixes[send.target].name : ""
                            width: parent.width
                            height: slotBox.row
                            Text {
                                x: 6
                                anchors.verticalCenter: parent.verticalCenter
                                width: parent.width - 34
                                text: sendRow.targetName !== "" ? (sendRow.send.pre ? "› " : "") + sendRow.targetName : ""
                                color: Style.strong
                                font.family: Style.font
                                font.pixelSize: Style.small
                                elide: Text.ElideRight
                            }
                            Text {
                                visible: sendRow.targetName !== ""
                                anchors { right: parent.right; rightMargin: 16; verticalCenter: parent.verticalCenter }
                                text: Number(sendRow.send.level).toFixed(1)
                                color: Style.accentInk
                                font.pixelSize: Style.small
                            }
                            Icon {
                                anchors { right: parent.right; rightMargin: 1; verticalCenter: parent.verticalCenter }
                                name: "chevronDown"; size: 10; color: Style.textDim
                            }
                            MouseArea {
                                id: sendMouse
                                anchors.fill: parent
                                hoverEnabled: true
                                // Drag the level up or down; click for the target.
                                property real startY
                                property real startLevel
                                property bool dragged: false
                                onPressed: (e) => { startY = e.y; startLevel = sendRow.send.level; dragged = false }
                                onPositionChanged: (e) => {
                                    if (!pressed || sendRow.targetName === "" || Math.abs(e.y - startY) < 3)
                                        return
                                    dragged = true
                                    timeline.setTrackSend(strip.trackIndex, sendRow.index, sendRow.send.target,
                                                          Math.max(-96, Math.min(15, Math.round((startLevel + (startY - e.y) * 0.25) * 10) / 10)), sendRow.send.pre)
                                }
                                // Alt-click resets the level to 0 dB: a double-click
                                // never arrived (the first click opens the menu).
                                onClicked: (e) => {
                                    if (dragged)
                                        return
                                    if ((e.modifiers & Qt.AltModifier) && sendRow.targetName !== "") {
                                        timeline.setTrackSend(strip.trackIndex, sendRow.index, sendRow.send.target, 0, sendRow.send.pre)
                                        return
                                    }
                                    sendMenu.row = sendRow.index
                                    sendMenu.popup()
                                }
                            }
                            PTip { text: qsTr("Send: click to pick a submix, drag up or down for its level, Alt-click for 0 dB"); visible: sendMouse.containsMouse }
                        }
                    }
                }
                PMenu {
                    id: sendMenu
                    property int row: 0
                    readonly property var send: (strip.sends || [])[row] || ({ target: -1, level: 0, pre: false })
                    PMenuItem { text: qsTr("None"); onTriggered: timeline.setTrackSend(strip.trackIndex, sendMenu.row, -1, 0, false) }
                    PMenuSeparator {}
                    Repeater {
                        model: timeline.submixes
                        PMenuItem {
                            required property var modelData
                            text: modelData.name
                            checkable: true
                            checked: sendMenu.send.target === modelData.submix
                            onTriggered: timeline.setTrackSend(strip.trackIndex, sendMenu.row, modelData.submix, sendMenu.send.level, sendMenu.send.pre)
                        }
                    }
                    PMenuItem { text: qsTr("New Submix Track"); onTriggered: { const i = timeline.addSubmix(); timeline.setTrackSend(strip.trackIndex, sendMenu.row, i, 0, false) } }
                    PMenuSeparator {}
                    PMenuItem {
                        enabled: sendMenu.send.target >= 0
                        text: qsTr("Pre-Fader")
                        checkable: true
                        checked: sendMenu.send.pre
                        onTriggered: timeline.setTrackSend(strip.trackIndex, sendMenu.row, sendMenu.send.target, sendMenu.send.level, !sendMenu.send.pre)
                    }
                }
            }

            // Output assignment.
            MiniCombo {
                visible: !mixer.clipMixer && !strip.master
                Layout.fillWidth: true
                options: [qsTr("Mix")].concat(strip.submix ? [] : timeline.submixes.map(m => m.name)).concat(strip.submix ? [] : [qsTr("New Submix Track")])
                current: strip.submix || strip.trackInfo.output === undefined ? 0 : strip.trackInfo.output + 1
                onPicked: (index) => {
                    if (strip.submix)
                        return
                    if (index === options.length - 1) {
                        const created = timeline.addSubmix()
                        timeline.setTrackFlag(strip.trackIndex, "output", created)
                    } else {
                        timeline.setTrackFlag(strip.trackIndex, "output", index - 1)
                    }
                }
            }
            // Phase correlation of the mix: +1 mono-compatible, 0 wide or
            // unrelated, below 0 (red) cancelling when folded to mono.
            Item {
                objectName: "mixCorrelation"
                visible: strip.master && !mixer.clipMixer
                Layout.preferredHeight: 16
                Layout.fillWidth: true
                // Only the visible Mix strip follows it (every strip had one).
                readonly property real value: visible && mixer.visible ? program.correlation : 0
                Rectangle {
                    anchors.fill: parent
                    anchors.topMargin: 4
                    anchors.bottomMargin: 4
                    color: Style.meterWell
                    border.color: Style.line
                    Rectangle { x: parent.width / 2; width: 1; height: parent.height; color: Style.textFaint }
                    Rectangle {
                        readonly property real at: (parent.parent.value + 1) / 2 * parent.width
                        x: Math.min(at, parent.width / 2)
                        width: Math.max(2, Math.abs(at - parent.width / 2))
                        height: parent.height
                        color: parent.parent.value < 0 ? Style.danger : "#4cbf5c"
                    }
                }
                PTip { visible: corrHover.hovered; text: visible ? qsTr("Phase correlation %1 (+1 mono, 0 wide, below 0 cancels in mono)").arg(parent.value.toFixed(2)) : "" }
                HoverHandler { id: corrHover }
            }

            readonly property string trackKind: strip.trackInfo.kind || ""
            readonly property bool surroundPan: !strip.master && !mixer.clipMixer && mixer.mixType === "5.1"
                                                && trackKind !== "5.1" && trackKind !== "adaptive"
            // Show Channel Volume (clip mixer's menu): the clip's left and
            // right levels (its Channel Volume), each its own knob.
            Row {
                objectName: "clipChannelVolume"
                Layout.alignment: Qt.AlignHCenter
                visible: mixer.clipMixer && !strip.master && prefs.clipMixerChannelVolume === true && strip.clip !== null
                spacing: 6
                Repeater {
                    model: [{ key: "left", label: "L" }, { key: "right", label: "R" }]
                    HeaderKnob {
                        required property var modelData
                        label: modelData.label
                        from: -96; to: 15; neutral: 0
                        value: mixer.paramOf(strip.clip, "channelGain", modelData.key, 0)
                        text: Number(value).toFixed(1)
                        onEdited: (v) => mixer.setClipParam(strip.clip, "channelGain", modelData.key, Math.round(v * 10) / 10)
                    }
                }
            }
            PanKnob {
                Layout.alignment: Qt.AlignHCenter
                visible: !strip.master && !parent.surroundPan && !(parent.trackKind === "5.1" && mixer.mixChannels > 2 && !mixer.clipMixer)
                         && !(parent.trackKind === "adaptive" && mixer.mixChannels > 2 && !mixer.clipMixer)
                value: strip.pan
                safe: strip.safePan
                onEdited: (value) => strip.writePan(value)
                onContextMenu: strip.openSafeMenu("pan")
            }
            SurroundPad {
                Layout.alignment: Qt.AlignHCenter
                visible: parent.surroundPan
                panX: strip.pan
                panY: strip.trackInfo.surroundY !== undefined ? strip.trackInfo.surroundY : 100
                center: strip.trackInfo.center || 0
                lfe: strip.trackInfo.lfe !== undefined ? strip.trackInfo.lfe : -96
                onMovedTo: (x, y) => { strip.writePan(x); timeline.setTrackFlag(strip.trackIndex, "surroundY", y) }
                onCenterEdited: (v) => timeline.setTrackFlag(strip.trackIndex, "center", v)
                onLfeEdited: (v) => timeline.setTrackFlag(strip.trackIndex, "lfe", v)
            }
            // Both wide track types expose direct channel assignments.
            Item {
                Layout.alignment: Qt.AlignHCenter
                visible: !strip.master && !mixer.clipMixer && mixer.mixChannels > 2 && (parent.trackKind === "5.1" || parent.trackKind === "adaptive")
                width: 80; height: 56
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 6
                    text: parent.parent.trackKind === "5.1" ? qsTr("5.1") : qsTr("Adaptive")
                    color: Style.textDim
                    font.pixelSize: Style.small
                }
                PButton {
                    objectName: "adaptiveRouting"
                    visible: parent.parent.trackKind === "adaptive" || parent.parent.trackKind === "5.1"
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: 26
                    compact: true
                    // Direct Output Assignment: the mapping itself as the
                    // label (each source channel's output), the matrix on click.
                    readonly property var shortNames: mixer.mixNames
                    readonly property var routes: {
                        const list = (strip.trackInfo.routes || []).slice()
                        for (let i = list.length; i < mixer.mixChannels; ++i)
                            list.push(i)
                        return list
                    }
                    text: routes.map(r => r < 0 ? "–" : (shortNames[r] || "?")).join(" ")
                    onClicked: routingPopup.openFor(strip.trackIndex, strip.trackInfo)
                }
            }
            Item { visible: strip.master; Layout.preferredHeight: 46 }

            MiniCombo {
                objectName: strip.master ? "masterAutomationMode" : ""
                visible: !mixer.clipMixer
                Layout.fillWidth: true
                readonly property var modes: ["off", "read", "latch", "touch", "write"]
                options: [qsTr("Off"), qsTr("Read"), qsTr("Latch"), qsTr("Touch"), qsTr("Write")]
                statusColors: ["", "#3aa655", "#d99a22", "#d99a22", "#d6453d"]
                current: Math.max(0, modes.indexOf(strip.mode))
                onPicked: (index) => timeline.setTrackAutomation(strip.trackIndex, modes[index])
            }
            Row {
                Layout.alignment: Qt.AlignHCenter
                spacing: 3
                MiniToggle {
                    visible: !strip.master
                    label: "M"
                    onColor: Style.mute
                    // A clip's Mute is its Volume Mute, keyframable as Premiere's
                    // (keyed at the playhead with Write Keyframes on).
                    on: mixer.clipMixer ? (strip.clip ? mixer.paramOf(strip.clip, "volume", "mute", 0) >= 0.5 : false) : strip.trackInfo.muted === true
                    tip: mixer.clipMixer ? qsTr("Mute Clip") : qsTr("Mute Track")
                    onClicked: mixer.clipMixer ? (strip.clip && mixer.setClipParam(strip.clip, "volume", "mute", on ? 0 : 1))
                                               : timeline.setTrackFlag(strip.trackIndex, "muted", !strip.trackInfo.muted)
                }
                MiniToggle {
                    visible: !mixer.clipMixer && !strip.submix && !strip.master
                    label: "S"
                    onColor: Style.solo
                    on: strip.trackInfo.solo === true
                    tip: qsTr("Solo Track")
                    onClicked: timeline.setTrackFlag(strip.trackIndex, "solo", !strip.trackInfo.solo)
                }
                MiniToggle {
                    visible: !mixer.clipMixer
                    label: "A"
                    on: strip.v.automated === true
                    // Nothing to clear: no click, no empty undo step.
                    enabled: strip.v.automated === true
                    tip: strip.v.automated ? qsTr("Clear this track's volume and pan automation") : qsTr("No automation recorded yet")
                    onClicked: timeline.clearTrackAutomation(strip.trackIndex, program.position)
                }
                // Record-enable, as Premiere's mixer R: the same arm as the
                // track header's R, for voice-over takes onto this track.
                MiniToggle {
                    objectName: "mixerRecordEnable"
                    visible: !mixer.clipMixer && !strip.submix && !strip.master
                    label: "R"
                    onColor: "#d6453d"
                    on: voiceOver.armedTrack === strip.trackIndex && strip.trackIndex >= 0
                    tip: on ? qsTr("Recording onto this track (click to disarm)") : qsTr("Enable track for recording")
                    onClicked: voiceOver.armedTrack = on ? -1 : strip.trackIndex
                }
            }
            Fader {
                Layout.fillHeight: true
                Layout.alignment: Qt.AlignHCenter
                Layout.minimumHeight: 120
                value: strip.volume
                // The Mix meters stop following the levels while the mixer is hidden, as the tracks' do.
                levelLeft: strip.master ? (mixer.visible ? program.levelLeft : 0) : strip.level
                levelRight: strip.master ? (mixer.visible ? program.levelRight : 0) : strip.level
                rmsLeft: strip.master && mixer.visible ? program.rmsLeft : -1
                rmsRight: strip.master && mixer.visible ? program.rmsRight : -1
                channelLevels: strip.master && mixer.visible && program.meterChannels === 6 ? program.channelLevels : []
                safe: strip.safeVolume
                onMoved: (dbValue) => strip.writeVolume(dbValue)
                onHeld: (down) => strip.touching = down
                onContextMenu: strip.openSafeMenu("volume")
            }
            HotNumber {
                Layout.alignment: Qt.AlignHCenter
                value: strip.volume
                from: -96
                to: 15
                decimals: 1
                step: 0.2
                onEdited: (v) => strip.writeVolume(v)
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 20
                color: Style.header
                Text {
                    anchors.centerIn: parent
                    width: parent.width - 4
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    text: strip.master ? qsTr("Mix")
                        : mixer.clipMixer ? (strip.clip ? strip.clip.name : qsTr("(no clip)"))
                        : strip.submix ? strip.trackInfo.label + "  " + strip.trackInfo.name
                        : strip.trackInfo.name + "  " + strip.trackInfo.label
                    color: Style.text
                    font.pixelSize: Style.small
                }
                // Double-click the strip's name to rename its track (or submix).
                MouseArea {
                    objectName: "stripName"
                    anchors.fill: parent
                    enabled: !strip.master && !mixer.clipMixer
                    onDoubleClicked: {
                        const index = strip.trackIndex
                        prompt.ask(strip.submix ? qsTr("Rename Submix") : qsTr("Rename Track"), strip.trackInfo.label || "",
                                   (text) => timeline.setTrackFlag(index, "name", text))
                    }
                }
            }
        }
    }

    // ---- Layout ----------------------------------------------------------------------
    ColumnLayout {
        anchors.fill: parent
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            // The gutter: show or hide the effect inserts.
            Rectangle {
                Layout.preferredWidth: 18
                Layout.fillHeight: true
                color: Style.panelAlt
                visible: !mixer.clipMixer
                IconButton {
                    y: 2
                    width: 18
                    implicitHeight: 18
                    icon: mixer.showEffects ? "chevronDown" : "chevronRight"
                    iconSize: 12
                    tip: qsTr("Show/Hide Effects and Sends")
                    onClicked: mixer.showEffects = !mixer.showEffects
                }
                // Brackets beside the inserts and the sends, as in Premiere.
                // From the slot box's own measures (18 px rows, 4 px under the
                // effects, 3 px gap): with 16 px rows the sends bracket began
                // about 10 px above the sends.
                readonly property int slotRow: 20
                Bracket { visible: mixer.showEffects; y: 22; height: mixer.visibleInsertRows * parent.slotRow; glyph: "fx" }
                Bracket { visible: mixer.showEffects; y: 22 + mixer.visibleInsertRows * parent.slotRow + 4 + 3; height: 2 * parent.slotRow; glyph: "sends" }
            }
            Flickable {
                WheelScroller {}
                id: stripView
                MouseArea {
                    width: Math.max(stripView.width, stripView.contentWidth)
                    height: stripView.height
                    z: -1
                    acceptedButtons: Qt.RightButton
                    onClicked: mixerMenu.popup()
                }
                PMenu {
                    id: mixerMenu
                    objectName: "mixerMenu"
                    PMenuItem { command: "sequence.addSubmix" }
                    PMenuItem { text: mixer.showEffects ? qsTr("Hide Effects and Sends") : qsTr("Show Effects and Sends"); onTriggered: mixer.showEffects = !mixer.showEffects }
                    // Hidden rows take no height (a blank row each in the clip mixer).
                    PMenuSeparator { visible: !mixer.clipMixer; height: visible ? implicitHeight : 0 }
                    PMenuItem { visible: !mixer.clipMixer; height: visible ? implicitHeight : 0; command: "mixer.showHideTracks" }
                    PMenuItem { objectName: "clipMixerWriteKeys"; visible: mixer.clipMixer; height: visible ? implicitHeight : 0; text: qsTr("Write Keyframes"); checkable: true
                                checked: prefs.clipMixerWriteKeys === true; onTriggered: prefs.set("clipMixerWriteKeys", checked) }
                    // How a fader move keys the clip while playing: Touch
                    // writes while held and returns over Automatch Time;
                    // Latch keeps writing the last value until playback stops.
                    PMenuItem { objectName: "clipMixerTouch"; visible: mixer.clipMixer; height: visible ? implicitHeight : 0; text: qsTr("Touch"); checkable: true
                                enabled: prefs.clipMixerWriteKeys === true; checked: prefs.clipMixerWriteMode !== "latch"; onTriggered: prefs.set("clipMixerWriteMode", "touch") }
                    PMenuItem { objectName: "clipMixerLatch"; visible: mixer.clipMixer; height: visible ? implicitHeight : 0; text: qsTr("Latch"); checkable: true
                                enabled: prefs.clipMixerWriteKeys === true; checked: prefs.clipMixerWriteMode === "latch"; onTriggered: prefs.set("clipMixerWriteMode", "latch") }
                    PMenuItem { objectName: "clipMixerChannelVolume"; visible: mixer.clipMixer; height: visible ? implicitHeight : 0; text: qsTr("Show Channel Volume"); checkable: true
                                checked: prefs.clipMixerChannelVolume === true; onTriggered: prefs.set("clipMixerChannelVolume", checked) }
                    // Show Audio Time Units: the mixer's times in seconds and samples (or ms).
                    PMenuItem { objectName: "mixerAudioUnits"; text: qsTr("Show Audio Time Units"); checkable: true; checked: mixer.audioUnits
                                onTriggered: prefs.set(mixer.clipMixer ? "clipMixerAudioUnits" : "mixerAudioUnits", checked) }
                    PMenuItem { visible: !mixer.clipMixer; height: visible ? implicitHeight : 0; text: qsTr("Loop"); shortcut: Ui.keyText("mixer.loop"); checkable: true; checked: program.loop
                                 onTriggered: { Ui.run("mixer.loop"); checked = Qt.binding(() => program.loop) } }
                    PMenuItem {
                        visible: !mixer.clipMixer
                        height: visible ? implicitHeight : 0
                        text: qsTr("Meter Input(s) Only")
                        shortcut: Ui.keyText("mixer.meterInputs")
                        checkable: true
                        checked: mixer.meterInputs
                        onTriggered: { Ui.run("mixer.meterInputs"); checked = Qt.binding(() => mixer.meterInputs) }
                    }
                    PMenuItem {
                        visible: !mixer.clipMixer
                        height: visible ? implicitHeight : 0
                        objectName: "touchAfterWrite"
                        text: qsTr("Switch to Touch after Write")
                        checkable: true
                        checked: prefs.mixerTouchAfterWrite === true
                        onTriggered: { Ui.run("mixer.touchAfterWrite"); checked = Qt.binding(() => prefs.mixerTouchAfterWrite === true) }
                    }
                }
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: strips.implicitWidth + 8
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.horizontal: PScrollBar {}
                Row {
                    id: strips
                    x: 4
                    y: 4
                    height: stripView.height - 12
                    spacing: 3
                    Repeater {
                        model: trackStripModel
                        Strip {
                            required property var modelData
                            height: strips.height
                            trackInfo: modelData
                            trackIndex: modelData.index
                            clip: mixer.clipMixer ? (mixer.clipsHere[modelData.index] || null) : null
                            enabled: !mixer.clipMixer || clip !== null
                            opacity: enabled ? 1 : 0.45
                        }
                    }
                    Repeater {
                        model: submixStripModel
                        Strip {
                            required property var modelData
                            height: strips.height
                            trackInfo: modelData
                            trackIndex: modelData.index
                            color: "#1d2430"
                            MouseArea {
                                anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
                                height: 24
                                acceptedButtons: Qt.RightButton
                                onClicked: submixMenu.popup()
                            }
                            PMenu {
                                id: submixMenu
                                PMenuItem { text: qsTr("Rename…"); onTriggered: Ui.run("internal.renameSubmix:" + modelData.submix) }
                                PMenuItem { text: qsTr("Delete Submix Track"); onTriggered: timeline.removeSubmix(modelData.submix) }
                            }
                        }
                    }
                    Strip {
                        visible: !mixer.clipMixer
                        height: strips.height
                        master: true
                        trackIndex: -2
                    }
                }
            }
        }
        // Transport, as at the foot of Premiere's mixer.
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 26
            color: Style.header
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                Text { objectName: "mixerTimecode"; text: mixer.visible ? mixer.timeText(program.position) : ""; color: Style.accentInk; font.pixelSize: Style.body; font.features: { "tnum": 1 } }
                Text { visible: mixer.meterInputs; text: qsTr("Metering inputs"); color: Style.meterWarm; font.pixelSize: Style.small }
                Item { Layout.fillWidth: true }
                IconButton { icon: "goIn"; tip: qsTr("Go to In"); onClicked: Ui.run("markers.goIn") }
                IconButton { icon: "goOut"; tip: qsTr("Go to Out"); onClicked: Ui.run("markers.goOut") }
                IconButton { icon: program.playing ? "pause" : "play"; tip: qsTr("Play/Stop"); onClicked: program.togglePlay() }
                IconButton { icon: "playInOut"; tip: qsTr("Play In to Out"); onClicked: Ui.run("play.inToOut") }
                IconButton { icon: "loop"; checked: program.loop; tip: qsTr("Loop"); onClicked: program.loop = !program.loop }
                Item { Layout.fillWidth: true }
                Text { text: mixer.timeText(timeline.duration); color: Style.textDim; font.pixelSize: Style.body; font.features: { "tnum": 1 } }
            }
        }
    }

    // An Adaptive track's routing: which output channel each source channel
    // of its clips feeds (Premiere's Audio Channel Mapping for the track).
    Popup {
        id: routingPopup
        objectName: "adaptiveRoutingPopup"
        property int track: -1
        property var routes: []
        function openFor(index, info) {
            track = index
            const list = (info.routes || []).slice()
            const count = info.kind === "5.1" ? 6 : Math.max(list.length, mixer.mixChannels)
            for (let i = list.length; i < count; ++i)
                list.push(i < mixer.mixChannels ? i : -1)
            routes = list
            open()
        }
        readonly property var outputNames: {
            const names = [qsTr("Off")]
            // Numbered channels read "Channel n"; named ones show their name.
            for (let i = 0; i < mixer.mixChannels; ++i)
                names.push(mixer.mixNames[i] === String(i + 1) ? qsTr("Channel %1").arg(i + 1) : qsTr("%1 (%2)").arg(mixer.mixNames[i]).arg(i + 1))
            return names
        }
        anchors.centerIn: Overlay.overlay
        modal: true
        padding: 12
        background: Rectangle { color: Style.panel; border.color: Style.line; radius: 4 }
        contentItem: ColumnLayout {
            spacing: 6
            Text { text: qsTr("Track Routing"); color: Style.text; font.pixelSize: Style.body; font.weight: Font.DemiBold }
            Repeater {
                model: routingPopup.routes.length
                delegate: RowLayout {
                    id: routeRow
                    required property int index
                    Text { Layout.preferredWidth: 90; text: qsTr("Source %1").arg(routeRow.index + 1); color: Style.textDim; font.pixelSize: Style.small }
                    PComboBox {
                        objectName: "route_" + routeRow.index
                        Layout.preferredWidth: 120
                        model: routingPopup.outputNames
                        currentIndex: routingPopup.routes[routeRow.index] + 1
                        onActivated: (i) => {
                            const next = routingPopup.routes.slice()
                            next[routeRow.index] = i - 1
                            routingPopup.routes = next
                            timeline.setTrackFlag(routingPopup.track, "routes", next)
                        }
                    }
                }
            }
            PButton { Layout.alignment: Qt.AlignRight; text: qsTr("Close"); onClicked: routingPopup.close() }
        }
    }
}
