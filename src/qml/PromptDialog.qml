import QtQuick
import QtQuick.Layouts

// Asks for one line of text: renames and the like.
PDialog {
    id: dialog
    width: 420
    property var accept: null
    // An empty answer only where the caller takes one ("no group"); else
    // OK waits for some text (callers failed silently or renamed to "").
    property bool allowEmpty: false
    function ask(heading, value, onAccept, emptyOk) {
        title = heading
        allowEmpty = emptyOk === true
        field.text = value
        accept = onAccept
        open()
        field.forceActiveFocus()
        field.selectAll()
    }
    PTextField {
        id: field
        width: parent.width
        onAccepted: if (ok.enabled) ok.clicked()
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton { id: ok; text: qsTr("OK"); primary: true; enabled: dialog.allowEmpty || field.text.trim() !== ""; onClicked: { dialog.close(); if (dialog.accept) dialog.accept(field.text) } }
    ]
}
