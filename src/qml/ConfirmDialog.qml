import QtQuick
import QtQuick.Layouts

PDialog {
    id: dialog
    width: 460
    property string body
    property string acceptText: qsTr("OK")
    property string otherText: ""
    property var onAccept: null
    property var onOther: null
    // A third button that leaves the dialog open (Copy Report), and a
    // dialog that only informs: no Cancel beside its OK.
    property string extraText: ""
    property var onExtra: null
    property bool informOnly: false
    // A question that deletes, replaces or clears: Enter (the default
    // button) is Cancel, so a stray Enter right after it shows changes
    // nothing; the action needs a click or Tab to it.
    readonly property bool destructive: /^(delete|replace|remove|clear|reset|restore|discard|overwrite)/i.test(acceptText)
        || [qsTr("Delete"), qsTr("Replace"), qsTr("Remove"), qsTr("Clear"), qsTr("Reset"), qsTr("Restore")].includes(acceptText)
    // Just a message and OK.
    function inform(heading, text) {
        ask(heading, text, qsTr("OK"), null)
        informOnly = true
    }
    function ask(heading, text, acceptLabel, accept, otherLabel, other) {
        title = heading
        body = text
        acceptText = acceptLabel
        onAccept = accept
        otherText = otherLabel || ""
        onOther = other || null
        extraText = ""
        onExtra = null
        informOnly = false
        open()
    }
    Text {
        width: parent.width
        text: dialog.body
        color: Style.text
        font.pixelSize: Style.body
        wrapMode: Text.Wrap
        renderType: Text.NativeRendering
    }
    buttons: [
        PButton { visible: dialog.extraText !== ""; text: dialog.extraText; onClicked: if (dialog.onExtra) dialog.onExtra() },
        PButton { visible: !dialog.informOnly; text: qsTr("Cancel"); primary: dialog.destructive; onClicked: dialog.close() },
        PButton { visible: dialog.otherText !== ""; text: dialog.otherText; onClicked: { dialog.close(); if (dialog.onOther) dialog.onOther() } },
        PButton { text: dialog.acceptText; primary: !dialog.destructive; onClicked: { dialog.close(); if (dialog.onAccept) dialog.onAccept() } }
    ]
}
