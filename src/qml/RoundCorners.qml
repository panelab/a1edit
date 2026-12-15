import QtQuick
Item {
    id: corners
    property real radius: Style.frameRadius
    property color borderColor: Style.border
    property real borderWidth: 1
    readonly property int ring: Math.ceil(radius * 0.45) + 1
    anchors.fill: parent; z: 1000; clip: true; visible: radius > 2
    Rectangle {
        anchors.fill: parent; anchors.margins: -corners.ring; radius: corners.radius + corners.ring; color: "transparent"; border.width: corners.ring
        border.color: Style.window
    }
    Rectangle { anchors.fill: parent; radius: corners.radius; color: "transparent"; border.width: corners.borderWidth; border.color: corners.borderColor }
}
