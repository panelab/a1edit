import QtQuick
import QtQuick.Window
import A1Edit
Window {
    id: output; color: "black"; title: qsTr("Video Output: %1").arg(timeline.activeName)
    property bool shown: false
    readonly property bool transmitting: prefs.playbackTransmit === true && prefs.transmitVideo === true
    readonly property var transmitScreen: {
        const screens = Qt.application.screens
        const named = screens.find(s => s.name === prefs.transmitScreen)
        if (named) return named
        return screens.length > 1 ? screens[1] : screens[0]
    }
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
    screen: quickTransmit ? transmitScreen : (monitor && monitor.Window.window ? monitor.Window.window.screen : Qt.application.screens[0])
    visibility: shown ? Window.FullScreen : quickTransmit ? (prefs.transmitFullScreen ? Window.FullScreen : Window.Windowed) : Window.Hidden
    onClosing: dismiss()
    function dismiss() {
        shown = false
        if (transmitting) prefs.set("playbackTransmit", false)
    }
    ProgramView {
        id: view; anchors.fill: parent; player: output.shown || output.quickTransmit ? program : null; focus: true
        Keys.onShortcutOverride: (event) => event.accepted = event.key === Qt.Key_Escape
        Keys.onPressed: (event) => {
            if (event.key === Qt.Key_Escape) {
                output.dismiss()
                event.accepted = true
            }
        }
        MouseArea {
            anchors.fill: parent; hoverEnabled: true; cursorShape: hideCursor.running || !containsMouse ? Qt.ArrowCursor : Qt.BlankCursor
            onPositionChanged: hideCursor.restart()
            onDoubleClicked: output.dismiss()
        }
        Timer { id: hideCursor; interval: 1500 }
    }
    Text {
        anchors { right: parent.right; bottom: parent.bottom; margins: 16 }
        visible: hideCursor.running; text: qsTr("Esc or double-click to return"); color: Style.textDim; font.pixelSize: Style.body + 2
    }
    property Item monitor: null
    onShownChanged: {
        if (shown) {
            view.forceActiveFocus()
            hideCursor.restart()
            requestActivate()
        } else if (monitor) { monitor.refreshViewSize() }
    }
}
