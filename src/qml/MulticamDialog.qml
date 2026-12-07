import QtQuick
import QtQuick.Layouts

// Create Multi-Camera Source Sequence: the picked clips, one camera each,
// lined up by their In points or by their sound.
PDialog {
    id: dialog
    title: qsTr("Create Multi-Camera Source Sequence")
    width: 440
    property var paths: []
    property bool byAudio: true
    function openFor(list) {
        paths = list
        nameField.text = (mediaPool.get(list[0]).name || "").replace(/\.[^.]+$/, "") + qsTr(" Multicam")
        open()
        nameField.forceActiveFocus()
        nameField.selectAll()
    }
    ColumnLayout {
        width: parent.width
        spacing: 10
        RowLayout {
            spacing: 8
            Text { text: qsTr("Name:"); color: Style.text; font.pixelSize: Style.body }
            PTextField { id: nameField; Layout.fillWidth: true }
        }
        Text { text: qsTr("Synchronize Point"); color: Style.textDim; font.pixelSize: Style.small; font.weight: Font.DemiBold }
        // One or the other: radio buttons (check boxes that flipped each
        // other read as two independent choices).
        PRadio { text: qsTr("Audio (a clap or any shared sound)"); source: () => dialog.byAudio; onToggled: if (checked) dialog.byAudio = true }
        PRadio { text: qsTr("In Points"); source: () => !dialog.byAudio; onToggled: if (checked) dialog.byAudio = false }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: qsTr("%n camera(s): %1", "", dialog.paths.length).arg(dialog.paths.map(p => p.split("/").pop()).join(", "))
            color: Style.textFaint
            font.pixelSize: Style.small
        }
    }
    property string pendingName: ""
    Connections {
        target: timeline
        function onMulticamReady(id) {
            if (dialog.pendingName === "")
                return
            if (id)
                Ui.toast(qsTr("Created %1. Drag it into a sequence, then cut between cameras with 1-9 in the multicam view.").arg(dialog.pendingName))
            dialog.pendingName = ""
        }
    }
    buttons: [
        PButton { text: qsTr("Cancel"); onClicked: dialog.close() },
        PButton {
            text: qsTr("OK")
            primary: true
            enabled: nameField.text.trim() !== "" // a name is needed
            onClicked: {
                dialog.close()
                // By audio the sounds are compared on a worker; multicamReady says when it's made.
                dialog.pendingName = nameField.text
                if (dialog.byAudio)
                    Ui.toast(qsTr("Lining up the cameras by sound…"))
                timeline.createMulticamLater(dialog.paths, nameField.text, dialog.byAudio)
            }
        }
    ]
}
