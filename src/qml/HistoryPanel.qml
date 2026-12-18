import QtQuick
import QtQuick.Controls
import A1Edit

ListView {
    WheelScroller {}
    id: list
    clip: true
    // Keyed on each step's serial: a new undo step adds its row only, a
    // merged step (a drag's) updates its row in place, and the 500-step cap
    // dropping the oldest removes one row instead of changing every text.
    // Read while shown, and once on showing: hidden, every edit and each
    // step of a drag rebuilt the list (3 ms a step with 400 steps).
    model: KeyedListModel { keyProperty: "serial"; values: list.entries }
    property var entries: []
    function syncEntries() { entries = timeline.historyEntries }
    Connections {
        target: timeline
        enabled: list.visible
        function onHistoryChanged() { list.syncEntries() }
    }
    onVisibleChanged: if (visible) syncEntries()
    Component.onCompleted: syncEntries()
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: PScrollBar {}
    onCountChanged: positionViewAtEnd()

    // Left and Right step through the states, Backspace deletes the
    // current one with everything after it (panel.history.*).
    function step(delta) {
        const next = Math.max(0, Math.min(count - 1, timeline.historyIndex + delta))
        if (next !== timeline.historyIndex)
            timeline.jumpToHistory(next)
        positionViewAtIndex(next, ListView.Contain)
    }
    function command(name) {
        if (name === "stepBackward")
            step(-1)
        else if (name === "stepForward")
            step(1)
        else if (name === "delete" && timeline.historyIndex > 0)
            clipOps.deleteHistory(timeline.historyIndex)
    }
    PanelKeys { id: keys; panel: "history" }
    Keys.onShortcutOverride: (event) => keys.override(event)
    Keys.onPressed: (event) => keys.press(event)

    delegate: Rectangle {
        required property int index
        required property var modelData
        width: ListView.view.width
        height: 26
        color: index === timeline.historyIndex ? Qt.alpha(Style.accent, 0.25) : mouse.containsMouse ? Style.hover : "transparent"
        Text {
            anchors { left: parent.left; leftMargin: 12; right: parent.right; rightMargin: 14; verticalCenter: parent.verticalCenter }
            elide: Text.ElideRight
            text: modelData.text
            color: index > timeline.historyIndex ? Style.textFaint : Style.text
            font.pixelSize: Style.body
        }
        MouseArea {
            id: mouse
            anchors.fill: parent
            hoverEnabled: true
            onClicked: {
                Ui.activePanel = "history"
                list.forceActiveFocus()
                timeline.jumpToHistory(index)
            }
        }
    }
}
