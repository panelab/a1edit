import QtQuick

// Rounds a frame's corners over whatever fills it. A Rectangle's radius
// shapes only its own fill: headers, lists and timelines inside stay square
// and cover the curve once it's more than a few pixels. Two static
// rectangles on top (a ring in the window's color outside the curve, and
// the frame's border along it) do it without a layer and its texture per
// frame. Nothing here takes the mouse.
Item {
    id: corners
    property real radius: Style.frameRadius
    property color borderColor: Style.border
    property real borderWidth: 1
    // The ring has to reach the frame's square corner: r·√2 from the
    // curve's center, so a little over 0.41·r thick.
    readonly property int ring: Math.ceil(radius * 0.45) + 1
    anchors.fill: parent
    z: 1000
    clip: true
    visible: radius > 3
    Rectangle {
        anchors.fill: parent
        anchors.margins: -corners.ring
        radius: corners.radius + corners.ring
        color: "transparent"
        border.width: corners.ring
        border.color: Style.window
    }
    Rectangle {
        anchors.fill: parent
        radius: corners.radius
        color: "transparent"
        border.width: corners.borderWidth
        border.color: corners.borderColor
    }
}
