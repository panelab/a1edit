import QtQuick

// The chip a drag carries: a kind icon and the item's name, with a count
// badge when several items go together. Compact and dark, edged in the
// accent, as macOS draws the label beside a dragged file.
Rectangle {
    id: chip
    property string label
    property int count: 1
    property string kind: "film"
    implicitWidth: Math.min(200, row.implicitWidth + 14)
    width: implicitWidth
    height: 20
    radius: 5
    color: Qt.alpha(Style.menu, 0.94)
    border.color: Qt.alpha(Style.accent, 0.9)
    border.width: 1
    Row {
        id: row
        x: 7
        anchors.verticalCenter: parent.verticalCenter
        spacing: 5
        Icon {
            anchors.verticalCenter: parent.verticalCenter
            name: chip.kind
            size: 11
            color: Style.accentInk
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, 150)
            text: chip.label
            color: Style.strong
            font.family: Style.font
            font.pixelSize: Style.small
            elide: Text.ElideMiddle
        }
        Rectangle {
            visible: chip.count > 1
            anchors.verticalCenter: parent.verticalCenter
            width: Math.max(14, badge.implicitWidth + 8)
            height: 14
            radius: 7
            color: Style.accent
            Text {
                id: badge
                anchors.centerIn: parent
                text: chip.count
                color: Style.accentText
                font.family: Style.font
                font.pixelSize: Math.max(8, Style.small - 2)
                font.bold: true
            }
        }
    }
}
