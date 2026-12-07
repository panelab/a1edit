import QtQuick

Rectangle {
    id: toast
    property string message
    width: Math.min(parent.width - 40, text.implicitWidth + 32)
    height: text.implicitHeight + 16
    radius: Math.min(6, theme.radius)
    color: Style.gray(0.169)
    border.color: Style.edge(0.239)
    opacity: 0
    visible: opacity > 0

    // A burst stacks (the last three, newest at the bottom) instead of each
    // replacing the one before within its 3 s; long text stays longer.
    property var lines: []
    Accessible.role: Accessible.AlertMessage
    Accessible.name: message
    function show(message) {
        Ui.logEvent(message)
        const keep = toast.opacity > 0 ? lines.filter(l => l !== message).slice(-2) : []
        lines = keep.concat([message])
        toast.message = lines.join("\n")
        hold.duration = Math.min(8000, 2400 + 40 * toast.message.length)
        fade.restart()
    }

    Text {
        id: text
        anchors.centerIn: parent
        width: Math.min(implicitWidth, toast.parent.width - 72)
        text: toast.message
        color: Style.strong
        wrapMode: Text.Wrap
        font.pixelSize: Style.body
    }
    SequentialAnimation {
        id: fade
        NumberAnimation { target: toast; property: "opacity"; to: 1; duration: Style.motion(120) }
        PauseAnimation { id: hold; duration: 3200 }
        NumberAnimation { target: toast; property: "opacity"; to: 0; duration: Style.motion(300) }
    }
}
