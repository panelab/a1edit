import QtQuick
import QtQuick.Window

// The recorder's area picker (A1 44): the screen being recorded, dimmed,
// with the part to record dragged out on it. Enter or Record Area starts
// the countdown, Full Screen takes all of it, Esc cancels the take.
Window {
    id: picker
    objectName: "areaPicker"
    readonly property bool asking: screenRecorder.state === "area"
    // The drag, in this window's pixels (the screen's logical ones).
    property rect selection: Qt.rect(0, 0, 0, 0)
    readonly property bool picked: selection.width >= 16 && selection.height >= 16

    flags: Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.Window
    color: "transparent"
    title: qsTr("Pick the Area to Record")

    // Made by a Loader while the recorder asks, so it costs nothing idle.
    Component.onCompleted: if (asking) ask()
    onAskingChanged: if (asking) ask(); else picker.close()
    function ask() {
        selection = Qt.rect(0, 0, 0, 0)
        const index = screenRecorder.areaScreenIndex
        if (index >= 0 && index < Qt.application.screens.length)
            picker.screen = Qt.application.screens[index]
        const r = screenRecorder.areaScreen
        picker.x = r.x; picker.y = r.y
        picker.width = Math.max(1, r.width); picker.height = Math.max(1, r.height)
        picker.showFullScreen()
        picker.requestActivate()
        keys.forceActiveFocus()
    }

    function confirm(whole) {
        const r = screenRecorder.areaScreen
        if (whole || !picked)
            screenRecorder.setArea(Qt.rect(0, 0, 0, 0))
        else
            screenRecorder.setArea(Qt.rect(r.x + selection.x, r.y + selection.y, selection.width, selection.height))
    }

    // Escape and Enter for the whole window: the bar's buttons took the
    // keyboard from `keys` once clicked or tabbed to.
    Shortcut { sequence: "Escape"; context: Qt.WindowShortcut; onActivated: screenRecorder.cancel() }
    Shortcut { sequences: ["Return", "Enter"]; context: Qt.WindowShortcut; onActivated: if (picker.picked) picker.confirm(false) }
    Item {
        id: keys
        anchors.fill: parent
        focus: true
        Keys.onEscapePressed: screenRecorder.cancel()
        Keys.onReturnPressed: if (picker.picked) picker.confirm(false)
        Keys.onEnterPressed: if (picker.picked) picker.confirm(false)

        // Dim everything but the selection: four bands around it.
        readonly property color shade: Qt.rgba(0, 0, 0, 0.45)
        readonly property rect s: picker.picked ? picker.selection : Qt.rect(0, 0, 0, 0)
        Rectangle { color: keys.shade; x: 0; y: 0; width: parent.width; height: keys.s.y }
        Rectangle { color: keys.shade; x: 0; y: keys.s.y + keys.s.height; width: parent.width; height: parent.height - y }
        Rectangle { color: keys.shade; x: 0; y: keys.s.y; width: keys.s.x; height: keys.s.height }
        Rectangle { color: keys.shade; x: keys.s.x + keys.s.width; y: keys.s.y; width: parent.width - x; height: keys.s.height }
        Rectangle {
            visible: picker.picked
            x: keys.s.x - 1; y: keys.s.y - 1
            width: keys.s.width + 2; height: keys.s.height + 2
            color: "transparent"
            border.color: Style.accent
            border.width: 1
        }
        // Its size, in the pixels it will record.
        Rectangle {
            visible: picker.picked
            x: Math.min(keys.s.x, parent.width - width)
            y: keys.s.y >= height + 6 ? keys.s.y - height - 6 : keys.s.y + 6
            width: sizeText.implicitWidth + 12
            height: sizeText.implicitHeight + 6
            radius: Style.radius
            color: Style.panel
            Text {
                id: sizeText
                anchors.centerIn: parent
                readonly property real dpr: picker.screen ? picker.screen.devicePixelRatio : 1
                text: Math.round(keys.s.width * dpr) + " × " + Math.round(keys.s.height * dpr)
                color: Style.text
                font.family: Style.font
                font.pixelSize: Style.small
                font.features: { "tnum": 1 }
            }
        }

        MouseArea {
            anchors.fill: parent
            property point from
            // A press inside the drawn region moves it; outside, a new one
            // starts; a click that barely moves keeps what was there.
            property bool moving: false
            property rect before
            property rect startRect
            cursorShape: moving ? Qt.ClosedHandCursor : Qt.CrossCursor
            onPressed: (mouse) => {
                from = Qt.point(mouse.x, mouse.y)
                before = picker.selection
                const s = picker.selection
                moving = picker.picked && mouse.x >= s.x && mouse.x <= s.x + s.width && mouse.y >= s.y && mouse.y <= s.y + s.height
                startRect = s
                if (!moving)
                    picker.selection = Qt.rect(mouse.x, mouse.y, 0, 0)
            }
            onPositionChanged: (mouse) => {
                if (moving) {
                    const nx = Math.max(0, Math.min(width - startRect.width, startRect.x + mouse.x - from.x))
                    const ny = Math.max(0, Math.min(height - startRect.height, startRect.y + mouse.y - from.y))
                    picker.selection = Qt.rect(nx, ny, startRect.width, startRect.height)
                    return
                }
                const x = Math.max(0, Math.min(mouse.x, width)), y = Math.max(0, Math.min(mouse.y, height))
                picker.selection = Qt.rect(Math.min(from.x, x), Math.min(from.y, y), Math.abs(x - from.x), Math.abs(y - from.y))
            }
            onReleased: (mouse) => {
                if (!moving && Math.hypot(mouse.x - from.x, mouse.y - from.y) < 4 && before.width > 0)
                    picker.selection = before
                moving = false
            }
            onDoubleClicked: if (picker.picked) picker.confirm(false)
        }

        // What to do with it.
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 48
            width: bar.implicitWidth + 16
            height: bar.implicitHeight + 12
            radius: Style.radius
            color: Style.panel
            Row {
                id: bar
                anchors.centerIn: parent
                spacing: 8
                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: picker.picked ? qsTr("Drag again to change it") : qsTr("Drag over the part of the screen to record")
                    color: Style.textDim
                    font.family: Style.font
                    font.pixelSize: Style.small
                }
                PButton { text: qsTr("Cancel"); onClicked: screenRecorder.cancel() }
                PButton { objectName: "areaFullScreen"; text: qsTr("Full Screen"); onClicked: picker.confirm(true) }
                PButton {
                    objectName: "areaRecord"
                    text: qsTr("Record Area")
                    enabled: picker.picked
                    onClicked: picker.confirm(false)
                }
            }
        }
    }
}
