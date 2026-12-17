import QtQuick

// One of a long menu's scroll arrows, as macOS draws them: a strip over
// the cut edge with a small chevron; resting the pointer on it scrolls
// the menu that way, steadily, until the end shows.
Rectangle {
    id: arrow
    property bool up: true
    property Flickable view: null
    property var hostWindow: undefined // the menu's, for the icon
    readonly property bool more: view !== null && view.interactive
        && (up ? view.contentY > view.originY + 0.5
               : view.contentY + view.height < view.originY + view.contentHeight - 0.5)
    visible: more
    z: 10
    width: view ? view.width : 0
    height: 18
    y: up ? 0 : (view ? view.height - height : 0)
    color: Style.menu
    Icon {
        hostWindow: arrow.hostWindow
        anchors.centerIn: parent
        name: arrow.up ? "chevronUp" : "chevronDown"
        size: 12
        color: Style.text
    }
    MouseArea {
        id: area
        anchors.fill: parent
        hoverEnabled: true
        // Taken here, so the row under the arrow isn't picked.
        acceptedButtons: Qt.LeftButton | Qt.RightButton
    }
    // About 300 px a second, as the system's menus scroll.
    FrameAnimation {
        running: area.containsMouse && arrow.more
        onTriggered: {
            const step = 300 * frameTime
            const top = arrow.view.originY, bottom = arrow.view.originY + arrow.view.contentHeight - arrow.view.height
            arrow.view.contentY = Math.max(top, Math.min(bottom, arrow.view.contentY + (arrow.up ? -step : step)))
        }
    }
}
