import QtQuick
Item {
    id: recorder
    property int pendingTrack: -1
    property real pendingFrame: 0
    property bool prerolled: false
    property int countdown: 0
    readonly property bool waiting: pendingTrack >= 0
    property int askingTrack: -1
    readonly property bool asking: askingTrack >= 0
    readonly property bool busy: waiting || asking || voiceOver.recording
    readonly property int activeTrack: asking ? askingTrack : waiting ? pendingTrack : voiceOver.recording ? voiceOver.track : -1
    readonly property bool postrolling: postroll.running
    property bool punching: false
    property real punchIn: -1
    property real punchOut: -1
    property int punchTrack: -1
    property bool punchArmed: false
    property bool punchDone: false
    property int lines: 0
    function lineTrack() { return voiceOver.armedTrack >= 0 ? voiceOver.armedTrack : timeline.audioTarget }
    function recordLine() {
        if (voiceOver.recording && !punching) {
            if (voiceOver.nextTake(Math.round(program.position))) lines += 1
            return true
        }
        if (busy) return false
        const track = lineTrack()
        if (track < 0) return false
        lines = 0
        start(track)
        return true
    }
    function redoLine() {
        if (!voiceOver.recording || punching) return false
        const at = voiceOver.fileFrame
        program.seek(at)
        return voiceOver.redoTake(at)
    }
    function stopLines() {
        if (!busy && !postrolling) return false
        stop()
        return true
    }
    function discardLine() {
        if (!voiceOver.recording || punching) return false
        const at = voiceOver.fileFrame
        voiceOver.discard()
        postroll.stop()
        program.pause()
        program.seek(at)
        return true
    }
    function runRecordingKey(sequence) {
        if (!voiceOver.recording || punching) return false
        if (sequence === "Return" || sequence === "Enter") { stop(); return true }
        if (sequence === "Backspace") { redoLine(); return true }
        if (sequence === "Escape") { discardLine(); return true }
        return false
    }
    function audioTrack(track) {
        const audio = timeline.tracks.filter(t => !t.video)
        if (audio.some(t => t.index === track)) return track
        if (audio.some(t => t.index === timeline.audioTarget)) return timeline.audioTarget
        return audio.length > 0 ? audio[0].index : -1
    }
    function checkArmed() {
        if (voiceOver.armedTrack >= 0 && !busy && !timeline.tracks.some(t => !t.video && t.index === voiceOver.armedTrack)) voiceOver.armedTrack = -1
    }
    Connections {
        target: timeline
        function onSequencesChanged() { recorder.checkArmed() }
    }
    function toggle(track) {
        if (busy)
            stop()
        else
            start(track)
    }
    function start(track) {
        if (busy) return
        const access = voiceOver.microphoneAccess()
        if (access !== 0) {
            if (access === 1) askingTrack = track
            voiceOver.requestMicrophone()
            return
        }
        postroll.stop()
        track = audioTrack(track)
        if (track < 0) {
            Ui.toast(qsTr("Add an audio track to record on."))
            return
        }
        if (timeline.inPoint >= 0 && timeline.outPoint > timeline.inPoint && program.position <= timeline.inPoint) {
            startPunch(track)
            return
        }
        const at = program.position
        const pre = prefs.voiceOverPrerollOn ? Math.round(prefs.voiceOverPreroll * timeline.fps) : 0
        pendingTrack = track
        pendingFrame = at
        prerolled = pre > 0 && at > 0
        if (!prerolled) {
            if (prefs.voiceOverCountdown) {
                countdown = 3
                voiceOver.cue(false)
                stillCountdown.restart()
            } else { begin() }
            return
        }
        countdown = 0
        program.seek(Math.max(0, at - pre))
        program.play()
    }
    function startPunch(track) {
        const preSeconds = prefs.voiceOverPrerollOn ? prefs.voiceOverPreroll : prefs.playbackPreroll
        const pre = Math.max(0, Math.round((preSeconds || 0) * timeline.fps))
        punching = true
        punchDone = false
        punchIn = timeline.inPoint
        punchOut = timeline.outPoint
        punchTrack = track
        pendingTrack = track
        pendingFrame = punchIn
        prerolled = true
        countdown = 0
        punchArmed = true
        program.seek(Math.max(0, punchIn - pre))
        program.play()
    }
    function armPunch() {
        punchArmed = false
        if (!voiceOver.startPunch(punchTrack, program.position, punchIn, punchOut, project.recordingsFolder())) {
            endPunch()
            program.pause()
        }
    }
    function endPunch() {
        punching = false
        punchArmed = false
        punchDone = false
        pendingTrack = -1
        countdown = 0
    }
    function reachOut() {
        punchDone = true
        const post = prefs.voiceOverPostrollOn ? prefs.voiceOverPostroll : prefs.playbackPostroll
        postroll.interval = Math.max(500, (post || 0) * 1000)
        postroll.restart()
    }
    function begin() {
        if (punching) {
            pendingTrack = -1
            countdown = 0
            return
        }
        const track = pendingTrack
        pendingTrack = -1
        countdown = 0
        if (voiceOver.start(track, pendingFrame, project.recordingsFolder())) {
            if (!program.playing) program.play()
        } else if (prerolled) { program.pause() }
    }
    function cancel() {
        stillCountdown.stop()
        pendingTrack = -1
        countdown = 0
    }
    function stop() {
        if (punching) {
            const early = waiting
            endPunch()
            postroll.stop()
            if (!early && voiceOver.recording) voiceOver.stop()
            program.pause()
            return
        }
        if (asking) {
            askingTrack = -1
            return
        }
        if (waiting) {
            cancel()
            program.pause()
            return
        }
        if (!voiceOver.recording) return
        voiceOver.stop()
        if (prefs.voiceOverPostrollOn && prefs.voiceOverPostroll > 0) {
            postroll.interval = Math.max(1, prefs.voiceOverPostroll) * 1000
            postroll.restart()
        }
        else
            program.pause()
    }
    Timer {
        id: stillCountdown; interval: 1000; repeat: true
        onTriggered: {
            if (!recorder.waiting) {
                stop()
                return
            }
            recorder.countdown -= 1
            if (recorder.countdown > 0) {
                voiceOver.cue(false)
            } else {
                stop()
                recorder.begin()
            }
        }
    }
    Timer {
        id: postroll; interval: Math.max(1, prefs.voiceOverPostroll) * 1000
        onTriggered: {
            if (recorder.punching) {
                recorder.endPunch()
                if (voiceOver.recording) voiceOver.stop()
            }
            program.pause()
        }
    }
    Binding { target: program; property: "runOn"; value: (voiceOver.recording && !recorder.punching) || Ui.voiceActive }
    Connections {
        target: voiceOver
        function onMicrophoneAnswered(allowed) {
            const track = recorder.askingTrack
            recorder.askingTrack = -1
            if (allowed && track >= 0) recorder.start(track)
        }
        function onRecordingChanged() {
            if (!voiceOver.recording && !program.playing && program.position > program.duration) program.seek(program.duration)
        }
    }
    Connections {
        target: program
        function onClockStarted() {
            if (recorder.punchArmed) recorder.armPunch()
        }
        function onPositionChanged() {
            if (recorder.punching && !recorder.waiting && !recorder.punchDone && program.position >= recorder.punchOut) {
                recorder.reachOut()
                return
            }
            if (!recorder.waiting || recorder.punchArmed) return
            const left = recorder.pendingFrame - program.position
            if (left <= 0) {
                recorder.begin()
                return
            }
            const seconds = Math.ceil(left / timeline.fps)
            if (seconds !== recorder.countdown) {
                recorder.countdown = seconds
                if (prefs.voiceOverCountdown) voiceOver.cue(false)
            }
        }
        function onPlayingChanged() {
            if (program.playing) return
            if (recorder.punching) recorder.endPunch()
            if (recorder.waiting) recorder.cancel()
            postroll.stop()
        }
    }
}
