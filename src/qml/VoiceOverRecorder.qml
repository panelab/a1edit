import QtQuick

// Runs a voice-over take as Voice-Over Record Settings asks: with preroll,
// playback starts that many seconds early and recording waits for the
// playhead (counting down, with sound cues if they're on); with postroll,
// playback runs on after the take stops. Track headers' microphone buttons
// go through here.
//
// Punch-in: with sequence In and Out marks set, playback starts a preroll
// before In (Voice-Over Record Settings' preroll, else Preferences >
// Playback > Preroll), counts down to In, and the take's clip lands
// exactly from In to Out on the track, over what was there. Playback runs
// on for the postroll and stops. The file itself records from the start
// of the preroll to the end of the postroll, so the clip has handles and
// lines up with picture however late the sound card starts.
Item {
    id: recorder
    // The track a take is waiting to start on (preroll), or -1.
    property int pendingTrack: -1
    property real pendingFrame: 0
    property bool prerolled: false
    // Whole seconds of preroll left, for the Program Monitor's countdown.
    property int countdown: 0
    readonly property bool waiting: pendingTrack >= 0
    // The track a take will start on once macOS's microphone prompt is
    // answered, or -1: nothing plays or counts down until it is allowed.
    property int askingTrack: -1
    readonly property bool asking: askingTrack >= 0
    readonly property bool busy: waiting || asking || voiceOver.recording
    // The track the take is for while it's asking, counting down or
    // recording (-1 otherwise), for the track header's and timeline's
    // status.
    readonly property int activeTrack: asking ? askingTrack : waiting ? pendingTrack : voiceOver.recording ? voiceOver.track : -1
    // Postroll: playback continues this long after the take stops.
    readonly property bool postrolling: postroll.running
    // A punch-in under way: its In and Out (Out exclusive), the track, and
    // whether playback has reached Out.
    property bool punching: false
    property real punchIn: -1
    property real punchOut: -1
    property int punchTrack: -1
    property bool punchArmed: false // waiting for playback's clock to start the file
    property bool punchDone: false

    // Line by line, as a narrator reads a script: one key starts recording
    // and, while it records, ends the line and goes straight on into the
    // next (each line its own clip, end to end); one throws the current
    // line away and records it again from its start; one stops.
    // Lines recorded since recording began this way, for the status.
    property int lines: 0
    // The armed track (its R lit), else the targeted audio track.
    function lineTrack() {
        return voiceOver.armedTrack >= 0 ? voiceOver.armedTrack : timeline.audioTarget
    }
    function recordLine() {
        if (voiceOver.recording && !punching) {
            if (voiceOver.nextTake(Math.round(program.position)))
                lines += 1
            return true
        }
        if (busy)
            return false
        const track = lineTrack()
        if (track < 0)
            return false
        lines = 0
        start(track)
        return true
    }
    function redoLine() {
        if (!voiceOver.recording || punching)
            return false
        const at = voiceOver.fileFrame
        program.seek(at)
        return voiceOver.redoTake(at)
    }
    function stopLines() {
        if (!busy && !postrolling)
            return false
        stop()
        return true
    }
    // Keys while a plain take records: Return stops and keeps it, Escape
    // stops and throws it away, Backspace records it again. True if used.
    // Stops and throws the line being recorded away; the playhead goes back
    // to where it began.
    function discardLine() {
        if (!voiceOver.recording || punching)
            return false
        const at = voiceOver.fileFrame
        voiceOver.discard()
        postroll.stop()
        program.pause()
        program.seek(at)
        return true
    }
    function runRecordingKey(sequence) {
        if (!voiceOver.recording || punching)
            return false
        if (sequence === "Return" || sequence === "Enter") { stop(); return true }
        if (sequence === "Backspace") { redoLine(); return true }
        if (sequence === "Escape") { discardLine(); return true }
        return false
    }
    // The audio track of the sequence on show a take goes to: `track` when
    // it is one, else the targeted audio track, else the first. An armed
    // track is a number, and after a switch of sequence that number could
    // be a video track: the take showed there and was never placed.
    function audioTrack(track) {
        const audio = timeline.tracks.filter(t => !t.video)
        if (audio.some(t => t.index === track))
            return track
        if (audio.some(t => t.index === timeline.audioTarget))
            return timeline.audioTarget
        return audio.length > 0 ? audio[0].index : -1
    }
    // An armed track that isn't an audio track of this sequence is let go.
    function checkArmed() {
        if (voiceOver.armedTrack >= 0 && !busy && !timeline.tracks.some(t => !t.video && t.index === voiceOver.armedTrack))
            voiceOver.armedTrack = -1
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
        if (busy)
            return
        // Asked before anything plays: the first take used to start its
        // countdown and playback under the system's prompt.
        const access = voiceOver.microphoneAccess()
        if (access !== 0) {
            if (access === 1)
                askingTrack = track
            voiceOver.requestMicrophone() // refused: it says where to allow it
            return
        }
        postroll.stop()
        track = audioTrack(track)
        if (track < 0) {
            Ui.toast(qsTr("Add an audio track to record on."))
            return
        }
        // A punch-in needs the playhead at or before In: parked there, the
        // take covers In to Out. Anywhere later the take starts where the
        // playhead is, marks or not; it used to jump back to In whenever a
        // range was marked.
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
            // No preroll to play: with Countdown Sound Cues on, count 3, 2,
            // 1 where the playhead stands, so it's clear the take is coming.
            if (prefs.voiceOverCountdown) {
                countdown = 3
                voiceOver.cue(false)
                stillCountdown.restart()
            } else {
                begin()
            }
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
    // Playback's clock is running from the preroll's first frame: the file
    // starts here, so its samples line up with the frames playing.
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
    // Out: the clip ends here; playback (and the file, as a handle) runs
    // on through the postroll, at least half a second, then stops, which
    // ends the take.
    function reachOut() {
        punchDone = true
        const post = prefs.voiceOverPostrollOn ? prefs.voiceOverPostroll : prefs.playbackPostroll
        postroll.interval = Math.max(500, (post || 0) * 1000)
        postroll.restart()
    }
    // The playhead has reached where the take belongs: record from here.
    function begin() {
        if (punching) {
            // The file is already running; the countdown ends.
            pendingTrack = -1
            countdown = 0
            return
        }
        const track = pendingTrack
        pendingTrack = -1
        countdown = 0
        // No "go" beep as the take begins: the microphone recorded it at
        // the head of every take. The countdown's beeps come before it.
        if (voiceOver.start(track, pendingFrame, project.recordingsFolder())) {
            if (!program.playing)
                program.play()
        } else if (prerolled) {
            program.pause()
        }
    }
    function cancel() {
        stillCountdown.stop()
        pendingTrack = -1
        countdown = 0
    }
    function stop() {
        if (punching) {
            // Before In nothing is kept; after, the clip ends where it stopped.
            const early = waiting
            endPunch()
            postroll.stop()
            if (!early && voiceOver.recording)
                voiceOver.stop()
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
        if (!voiceOver.recording)
            return
        voiceOver.stop()
        if (prefs.voiceOverPostrollOn && prefs.voiceOverPostroll > 0) {
            postroll.interval = Math.max(1, prefs.voiceOverPostroll) * 1000
            postroll.restart()
        }
        else
            program.pause()
    }
    // The countdown without preroll: a second a step, the playhead still.
    Timer {
        id: stillCountdown
        interval: 1000
        repeat: true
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
        id: postroll
        interval: Math.max(1, prefs.voiceOverPostroll) * 1000
        onTriggered: {
            if (recorder.punching) {
                recorder.endPunch()
                if (voiceOver.recording)
                    voiceOver.stop()
            }
            program.pause()
        }
    }
    // Playback runs on past the end while a take records, and always in a
    // Voice sequence (as Audition's multitrack: play and record anywhere).
    Binding { target: program; property: "runOn"; value: (voiceOver.recording && !recorder.punching) || Ui.voiceActive }
    // A take records until it is stopped: playback runs on past the end of
    // the sequence instead of pausing there, which used to end the take as
    // soon as the playhead reached the last clip. A punch-in has its Out.
    Connections {
        target: voiceOver
        function onMicrophoneAnswered(allowed) {
            const track = recorder.askingTrack
            recorder.askingTrack = -1
            if (allowed && track >= 0)
                recorder.start(track)
        }
        function onRecordingChanged() {
            if (!voiceOver.recording && !program.playing && program.position > program.duration)
                program.seek(program.duration)
        }
    }
    Connections {
        target: program
        function onClockStarted() {
            if (recorder.punchArmed)
                recorder.armPunch()
        }
        function onPositionChanged() {
            if (recorder.punching && !recorder.waiting && !recorder.punchDone && program.position >= recorder.punchOut) {
                recorder.reachOut()
                return
            }
            if (!recorder.waiting || recorder.punchArmed)
                return
            const left = recorder.pendingFrame - program.position
            if (left <= 0) {
                recorder.begin()
                return
            }
            const seconds = Math.ceil(left / timeline.fps)
            if (seconds !== recorder.countdown) {
                recorder.countdown = seconds
                if (prefs.voiceOverCountdown)
                    voiceOver.cue(false)
            }
        }
        // Stopping playback during preroll calls the take off; during
        // postroll it just ends the postroll.
        function onPlayingChanged() {
            if (program.playing)
                return
            if (recorder.punching)
                recorder.endPunch()
            if (recorder.waiting)
                recorder.cancel()
            postroll.stop()
        }
    }
}
