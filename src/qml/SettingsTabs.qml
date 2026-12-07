import QtQuick
import QtQuick.Layouts

// Text tabs with an underline under the current one (Project Settings).
RowLayout {
    id: tabs
    property var labels: []
    property int current: 0
    signal picked(int index)
    spacing: 26
    Repeater {
        model: tabs.labels
        Item {
            required property int index
            required property string modelData
            implicitWidth: label.implicitWidth
            implicitHeight: label.implicitHeight + 10
            Text {
                id: label
                text: modelData
                color: index === tabs.current ? Style.strong : Style.textDim
                font.family: Style.font
                font.pixelSize: Style.title
                renderType: Text.NativeRendering
            }
            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 2
                color: Style.strong
                visible: index === tabs.current
            }
            MouseArea {
                anchors.fill: parent
                cursorShape: Qt.PointingHandCursor
                onClicked: { tabs.current = index; tabs.picked(index) }
            }
            // Page tabs from the keyboard too: Tab to one, Left/Right to the
            // next, Space to show it.
            function pick(i) { const n = Math.max(0, Math.min(tabs.labels.length - 1, i)); tabs.current = n; tabs.picked(n) }
            activeFocusOnTab: true
            Accessible.role: Accessible.PageTab
            Accessible.name: modelData
            Accessible.selected: index === tabs.current
            Accessible.onPressAction: pick(index)
            Keys.onSpacePressed: pick(index)
            Keys.onLeftPressed: pick(tabs.current - 1)
            Keys.onRightPressed: pick(tabs.current + 1)
            Rectangle { anchors.fill: parent; anchors.margins: -3; color: "transparent"; border.color: Style.accent; radius: 3; visible: parent.activeFocus }
        }
    }
}
