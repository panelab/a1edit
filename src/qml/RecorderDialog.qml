import QtQuick
import QtQuick.Layouts

// File > Record Screen: picks what to capture alongside the screen, then
// hands over to the desktop's own picker on Wayland (a monitor or a
// window), or records a screen natively on X11, Windows and macOS; with
// Area, a part of it dragged out on the area picker. Then it counts down
// and records. Pause, Resume and Stop stay here; stopping puts
// the recording on a new sequence with its canvas, cursor and zooms.
PDialog {
    id: dialog
    title: qsTr("Record Screen")
    width: 380
    modal: false
    readonly property string phase: screenRecorder.state
    readonly property bool busy: phase !== "idle"

    // GStreamer's first plugin scan takes seconds; doing it while I pick
    // the options keeps the first take from starting late.
    // Read when the dialog opens (macOS: Input Monitoring may have been
    // granted since).
    property bool keysAllowed: true
    // A1 139: X11 and Windows record one window; listed when Window is
    // chosen (and again on reopening), not polled.
    readonly property bool canPickWindow: screenRecorder.backend === "x11" || screenRecorder.backend === "windows"
    property var windowList: []
    function listWindows() { windowList = screenRecorder.windows() }
    onAboutToShow: {
        screenRecorder.prepare()
        keysAllowed = screenRecorder.keystrokeAccess()
        if (what.currentIndex === 2)
            listWindows()
    }

    function clock(seconds) {
        const s = Math.floor(seconds)
        const pad = (n) => (n < 10 ? "0" : "") + n
        return pad(Math.floor(s / 3600)) + ":" + pad(Math.floor(s / 60) % 60) + ":" + pad(s % 60)
    }
    function record() {
        const ok = screenRecorder.start({
            microphone: mic.checked, systemAudio: system.checked, webcam: webcam.checked,
            sidecar: sidecar.checked, hideCursor: hideCursor.checked,
            countdown: [0, 3, 5][countdownBox.currentIndex],
            pickArea: what.currentIndex === 1,
            screen: screenBox.visible ? screenBox.currentIndex : -1,
            window: what.currentIndex === 2 && windowBox.currentIndex >= 0 && windowBox.currentIndex < dialog.windowList.length
                    ? dialog.windowList[windowBox.currentIndex].id : "",
            stopKey: prefs.recorderStopKey || "Ctrl+Shift+F10"
        })
        if (!ok && screenRecorder.lastError !== "")
            Ui.toast(screenRecorder.lastError)
    }

    ColumnLayout {
        width: parent.width
        spacing: 6

        Text {
            Layout.fillWidth: true
            text: qsTr("Record along with the screen")
            color: Style.textDim
            font.family: Style.font
            font.pixelSize: Style.small
            font.capitalization: Font.AllUppercase
            font.weight: Font.DemiBold
        }
        RowLayout {
            spacing: 8
            Text { text: qsTr("Record"); color: Style.text; font.family: Style.font; font.pixelSize: Style.body }
            PComboBox {
                id: what
                objectName: "recordWhat"
                Layout.preferredWidth: 130
                model: screenRecorder.backend === "portal" ? [qsTr("Picked Source"), qsTr("Area")]
                     : dialog.canPickWindow ? [qsTr("Full Screen"), qsTr("Area"), qsTr("Window")]
                     : [qsTr("Full Screen"), qsTr("Area")]
                enabled: !dialog.busy
                onActivated: if (currentIndex === 2) dialog.listWindows()
            }
            PComboBox {
                id: windowBox
                objectName: "recordWindowChoice"
                Layout.fillWidth: true
                visible: what.currentIndex === 2
                model: dialog.windowList.length
                       ? dialog.windowList.map(w => w.title + "  (" + w.width + " × " + w.height + ")")
                       : [qsTr("No windows to record")]
                enabled: !dialog.busy && dialog.windowList.length > 0
            }
            PComboBox {
                id: screenBox
                objectName: "recordScreenChoice"
                Layout.fillWidth: true
                // The desktop's picker chooses on Wayland.
                visible: screenRecorder.backend !== "portal" && what.currentIndex !== 2 && model.length > 1
                model: dialog.visible ? screenRecorder.screenNames() : []
                enabled: !dialog.busy
            }
        }
        PCheckBox { id: mic; objectName: "recordMic"; text: qsTr("Microphone"); checked: true; enabled: !dialog.busy }
        PCheckBox {
            id: system
            text: screenRecorder.systemAudioAvailable ? qsTr("System Audio")
                  : screenRecorder.backend === "macos" ? qsTr("System Audio (needs macOS 13 or later)")
                  : screenRecorder.backend === "windows" ? qsTr("System Audio (no output device)")
                  : qsTr("System Audio (needs a loopback device)")
            enabled: !dialog.busy && screenRecorder.systemAudioAvailable
        }
        PCheckBox {
            id: webcam
            text: screenRecorder.webcamPresent ? qsTr("Webcam") : qsTr("Webcam (none found)")
            enabled: !dialog.busy && screenRecorder.webcamPresent
        }
        PCheckBox { id: sidecar; text: qsTr("Cursor, Clicks and Keys"); checked: true; enabled: !dialog.busy }
        PCheckBox {
            id: hideCursor
            Layout.leftMargin: 22
            text: qsTr("Hide the System Cursor (redrawn in the edit)")
            checked: true
            enabled: !dialog.busy && sidecar.checked
        }
        Text {
            Layout.fillWidth: true
            Layout.leftMargin: 22
            visible: sidecar.checked && ((screenRecorder.backend === "macos" && !dialog.keysAllowed) || (screenRecorder.backend === "portal" && !screenRecorder.inputEvents))
            wrapMode: Text.WordWrap
            text: screenRecorder.backend === "macos"
                  ? qsTr("The cursor and clicks are saved. For keys, allow A1Edit under Privacy & Security > Input Monitoring (asked when you record) and reopen it.")
                  : qsTr("Only the cursor's path is saved: clicks and keys need read access to /dev/input (the input group).")
            color: Style.textFaint
            font.family: Style.font
            font.pixelSize: Style.small
        }
        RowLayout {
            Layout.topMargin: 4
            spacing: 8
            Text { text: qsTr("Countdown"); color: Style.text; font.family: Style.font; font.pixelSize: Style.body }
            PComboBox {
                id: countdownBox
                Layout.preferredWidth: 110
                model: [qsTr("None"), qsTr("3 seconds"), qsTr("5 seconds")]
                currentIndex: 1
                enabled: !dialog.busy
            }
        }
        // The key that stops the take from any app (A1 140): click, press.
        RowLayout {
            spacing: 8
            Text { text: qsTr("Stop key"); color: Style.text; font.family: Style.font; font.pixelSize: Style.body }
            PButton {
                id: stopKeyField
                objectName: "stopKeyField"
                property bool listening: false
                property string refused: ""
                Layout.preferredWidth: 150
                enabled: !dialog.busy
                text: listening ? qsTr("Press a key…") : screenRecorder.keyLabel(prefs.recorderStopKey || "Ctrl+Shift+F10")
                onClicked: { refused = ""; listening = true; dialog.requestActivate(); forceActiveFocus() }
                // Not on focus loss: window activation can flap it. Escape,
                // a key, or closing the dialog end the listening.
                Connections { target: dialog; function onVisibleChanged() { stopKeyField.listening = false } }
                Keys.onPressed: (event) => {
                    if (!listening)
                        return
                    event.accepted = true
                    take(event.key, event.modifiers)
                }
                // A pressed key while listening: Escape gives up, a modifier
                // alone waits, a key that can't be global is refused.
                function take(key, modifiers) {
                    if (key === Qt.Key_Escape) { listening = false; return }
                    const sequence = screenRecorder.keySequence(key, modifiers)
                    if (sequence === "")
                        return
                    listening = false
                    if (!screenRecorder.stopKeyValid(sequence)) {
                        refused = sequence
                        return
                    }
                    prefs.set("recorderStopKey", sequence)
                    screenRecorder.setStopKey(sequence)
                }
            }
            Text {
                Layout.fillWidth: true
                visible: stopKeyField.refused !== ""
                text: qsTr("%1 can't stop it from other apps; use an F key, or a letter with Ctrl or Alt").arg(stopKeyField.refused)
                color: Style.textDim
                font.family: Style.font
                font.pixelSize: Style.small
                wrapMode: Text.WordWrap
            }
        }

        // The take: its time, or the countdown.
        Rectangle {
            Layout.fillWidth: true
            Layout.topMargin: 6
            implicitHeight: 44
            color: Style.field
            radius: Style.radius
            Row {
                anchors.centerIn: parent
                spacing: 8
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 10; height: 10; radius: 5
                    color: dialog.phase === "recording" ? Style.danger : Style.textFaint
                    SequentialAnimation on opacity {
                        running: dialog.phase === "recording" && !Style.reduceMotion
                        loops: Animation.Infinite
                        NumberAnimation { to: 0.3; duration: 600 }
                        NumberAnimation { to: 1; duration: 600 }
                    }
                }
                Text {
                    objectName: "recordClock"
                    text: dialog.phase === "countdown" ? qsTr("Starting in %1").arg(screenRecorder.countdown)
                          : dialog.phase === "selecting" ? qsTr("Pick what to record")
                          : dialog.phase === "finishing" ? qsTr("Finishing")
                          : dialog.clock(screenRecorder.elapsed) + (dialog.phase === "paused" ? "  " + qsTr("Paused") : "")
                    color: Style.text
                    font.family: Style.font
                    font.pixelSize: 18
                    font.features: { "tnum": 1 }
                    renderType: Text.NativeRendering
                }
            }
        }
        // How to stop from another app, once the take is under way.
        Text {
            objectName: "stopShortcutHint"
            Layout.fillWidth: true
            visible: dialog.phase === "countdown" || dialog.phase === "recording" || dialog.phase === "paused"
            text: screenRecorder.stopShortcutMethod !== ""
                  ? qsTr("Press %1 in any app to stop").arg(screenRecorder.stopShortcut)
                  : qsTr("Stop here; this desktop has no global shortcut for it")
            color: Style.textDim
            font.family: Style.font
            font.pixelSize: Style.small
            wrapMode: Text.WordWrap
            horizontalAlignment: Text.AlignHCenter
            renderType: Text.NativeRendering
        }
    }

    buttons: [
        // Cancel during a take throws the recording away: asked first.
        PButton {
            text: dialog.busy ? qsTr("Cancel") : qsTr("Close")
            onClicked: {
                if (!dialog.busy) {
                    dialog.close()
                } else if (dialog.phase === "recording" || dialog.phase === "paused") {
                    confirm.ask(qsTr("Discard the recording?"), qsTr("What has been recorded so far will be deleted."),
                                qsTr("Discard"), () => screenRecorder.cancel())
                } else {
                    screenRecorder.cancel()
                }
            }
        },
        PButton {
            visible: dialog.phase === "recording" || dialog.phase === "paused"
            text: dialog.phase === "paused" ? qsTr("Resume") : qsTr("Pause")
            onClicked: dialog.phase === "paused" ? screenRecorder.resume() : screenRecorder.pause()
        },
        PButton {
            objectName: "recordButton"
            primary: true
            enabled: screenRecorder.available && dialog.phase !== "finishing" && dialog.phase !== "selecting"
                     && (dialog.busy || what.currentIndex !== 2 || dialog.windowList.length > 0)
            text: dialog.phase === "recording" || dialog.phase === "paused" || dialog.phase === "countdown" ? qsTr("Stop") : qsTr("Record")
            onClicked: dialog.busy ? screenRecorder.stop() : dialog.record()
        }
    ]

    Connections {
        target: screenRecorder
        function onFinished(sequenceId, file) {
            Ui.toast(qsTr("Recording placed on a new sequence"))
            dialog.close()
        }
        function onFailed(message) { Ui.toast(message) }
        function onWarning(message) { Ui.toast(message) }
    }
}
