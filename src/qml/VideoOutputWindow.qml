import QtQuick
import QtQuick.Window
import A1Edit

// The header bar's Maximize video output: the Program Monitor's picture
// alone, full screen on a black background, for showing a cut to someone.
// The editing shortcuts still work; Escape or a double-click comes back.
Window {
    id: output
    color: "black"
    title: qsTr("Video Output: %1").arg(timeline.activeName)
    // Visible full screen while it's shown, gone otherwise.
    property bool shown: false
    // Preferences > Playback > Transmit: the Program picture kept on another
    // display (the chosen screen, or the next one), full screen or in a window.
    readonly property bool transmitting: prefs.playbackTransmit === true && prefs.transmitVideo === true
    readonly property var transmitScreen: {
        const screens = Qt.application.screens
        const named = screens.find(s => s.name === prefs.transmitScreen)
        if (named)
            return named
        return screens.length > 1 ? screens[1] : screens[0]
    }
    // "HDR to an HDR display": Transmit goes through a window of its own
    // with an HDR10 swapchain (hdroutput.cpp) instead of this Qt Quick one.
    readonly property bool hdrTransmit: transmitting && prefs.transmitHdr === true && hdrOutput.supported
    readonly property string hdrRequest: hdrTransmit ? (prefs.transmitScreen || "") + "|" + (prefs.transmitFullScreen === true) : ""
    onHdrRequestChanged: {
        if (hdrRequest === "")
            hdrOutput.close()
        else
            hdrOutput.show(prefs.transmitScreen || "", prefs.transmitFullScreen === true)
    }
    Component.onCompleted: if (hdrRequest !== "") hdrOutput.show(prefs.transmitScreen || "", prefs.transmitFullScreen === true)
    Connections {
        target: hdrOutput
        function onDismissed() { output.dismiss() }
    }
    readonly property bool quickTransmit: transmitting && !hdrTransmit
    // Maximize Video Output fills the screen the editor is on, not always
    // the first one (with the editor on a second display it covered a
    // screen nobody was looking at).
    screen: quickTransmit ? transmitScreen : (monitor && monitor.Window.window ? monitor.Window.window.screen : Qt.application.screens[0])
    visibility: shown ? Window.FullScreen : quickTransmit ? (prefs.transmitFullScreen ? Window.FullScreen : Window.Windowed) : Window.Hidden
    onClosing: dismiss()
    // Escape, a double-click or closing: back to the monitor, and Transmit
    // off if it was what showed the window.
    function dismiss() {
        shown = false
        if (transmitting)
            prefs.set("playbackTransmit", false)
    }

    ProgramView {
        id: view
        anchors.fill: parent
        player: output.shown || output.quickTransmit ? program : null
        focus: true
        Keys.onShortcutOverride: (event) => event.accepted = event.key === Qt.Key_Escape
        Keys.onPressed: (event) => {
            if (event.key === Qt.Key_Escape) {
                output.dismiss()
                event.accepted = true
            }
        }
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: hideCursor.running || !containsMouse ? Qt.ArrowCursor : Qt.BlankCursor
            onPositionChanged: hideCursor.restart()
            onDoubleClicked: output.dismiss()
        }
        // The pointer hides itself after a moment still.
        Timer { id: hideCursor; interval: 1500 }
    }
    Text {
        anchors { right: parent.right; bottom: parent.bottom; margins: 16 }
        visible: hideCursor.running
        text: qsTr("Esc or double-click to return")
        color: "#a0a0a0"
        font.pixelSize: 13
    }
    // The Program Monitor, whose picture size the player goes back to.
    property Item monitor: null
    onShownChanged: {
        if (shown) {
            view.forceActiveFocus()
            hideCursor.restart()
            requestActivate()
        } else if (monitor) {
            // The player renders at the last view's size; a zoom there and
            // back hands it the monitor's size again.
            const z = monitor.zoom
            monitor.zoom = z + 0.001
            monitor.zoom = z
        }
    }
}
