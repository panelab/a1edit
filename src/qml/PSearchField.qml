import QtQuick

PTextField {
    id: field
    rightPadding: text.length > 0 ? height + 3 : 7

    IconButton {
        objectName: "clearSearch"
        visible: field.text.length > 0
        anchors.right: parent.right
        height: parent.height
        width: height
        icon: "close"
        iconSize: 11
        tip: qsTr("Clear search")
        onClicked: {
            field.forceActiveFocus()
            field.clear()
        }
    }
}
