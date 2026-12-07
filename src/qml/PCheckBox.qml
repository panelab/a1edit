import QtQuick
import QtQuick.Controls.Basic

CheckBox {
    id: box
    // A box that shows a value it doesn't own: give `source` (a function
    // returning the value) instead of binding `checked`. A click toggles the
    // box and so breaks a `checked` binding (Qt sets it); with `source` the
    // box binds to it again once the click's handlers have run, so a later
    // undo, preset or "All" button shows.
    property var source: null
    checked: source ? source() : false
    onToggled: if (source) Qt.callLater(() => { if (box.source) box.checked = Qt.binding(() => box.source()) })
    font.family: Style.font
    font.pixelSize: Style.body
    spacing: 8
    padding: 2
    focusPolicy: Qt.TabFocus
    indicator: Rectangle {
        x: box.leftPadding
        anchors.verticalCenter: parent.verticalCenter
        // Premiere's checkbox: an outlined rounded square that fills light
        // grey with a dark tick when on.
        implicitWidth: 16
        implicitHeight: 16
        radius: 3
        color: box.checked ? (box.hovered ? Style.strong : Style.gray(0.84)) : box.hovered ? Style.hover : "transparent"
        border.width: box.checked ? 0 : 2
        border.color: box.visualFocus ? Style.accent : box.hovered ? Style.gray(0.75) : Style.gray(0.62)
        opacity: box.enabled ? 1 : 0.45
        Icon {
            anchors.centerIn: parent
            visible: box.checked
            name: "check"
            size: 13
            color: Style.light ? "white" : "#1b1b1b"
        }
    }
    contentItem: Text {
        leftPadding: box.indicator.width + box.spacing
        text: box.text
        font: box.font
        color: box.enabled ? Style.text : Style.textFaint
        verticalAlignment: Text.AlignVCenter
        wrapMode: Text.Wrap
        renderType: Text.NativeRendering
    }
}
