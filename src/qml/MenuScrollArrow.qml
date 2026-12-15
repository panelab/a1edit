import QtQuick
Rectangle {
    id: arrow
    property bool up: true
    property Flickable view: null
    readonly property bool more: view !== null && view.interactive
        && (up ? view.contentY > view.originY + 0.5
               : view.contentY + view.height < view.originY + view.contentHeight - 0.5)
    visible: more; z: 10; width: view ? view.width : 0; height: 18; y: up ? 0 : (view ? view.height - height : 0); color: Style.menu
    Icon { anchors.centerIn: parent; name: arrow.up ? "chevronUp" : "chevronDown"; size: 12; color: Style.text }
    MouseArea { id: area; anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.LeftButton | Qt.RightButton }
    FrameAnimation {
        running: area.containsMouse && arrow.more
        onTriggered: {
            const step = 300 * frameTime
            const top = arrow.view.originY, bottom = arrow.view.originY + arrow.view.contentHeight - arrow.view.height
            arrow.view.contentY = Math.max(top, Math.min(bottom, arrow.view.contentY + (arrow.up ? -step : step)))
        }
    }
}
