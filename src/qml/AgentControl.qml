import QtQuick
import QtQuick.Layouts

// Attach mode in the window: hands the command list to the agent bridge,
// asks me before an agent's destructive tool runs, and says what each
// agent request did (it is one step in Edit > Undo).
Item {
    id: control
    visible: false

    // Ui.registry is set when Main.qml's command list completes.
    Connections {
        target: Ui
        function onRegistryChanged() { if (Ui.registry) agentBridge.setUiRegistry(Ui.registry) }
    }
    Component.onCompleted: if (Ui.registry) agentBridge.setUiRegistry(Ui.registry)

    Connections {
        target: agentBridge
        function onConfirmRequested(question) {
            dialog.question = question
            dialog.answered = false
            dialog.open()
        }
        function onActed(text) { Ui.toast(text) }
        function onConfirmExpired() {
            if (!dialog.visible)
                return
            dialog.answered = true // already a no
            dialog.close()
            Ui.toast(qsTr("The agent's request timed out and was denied."))
        }
    }

    PDialog {
        id: dialog
        objectName: "agentConfirm"
        width: 420
        title: qsTr("Allow Agent Action?")
        property string question
        property bool answered: false
        function reply(yes) {
            answered = true
            agentBridge.answer(yes)
            close()
        }
        onClosed: if (!answered) agentBridge.answer(false)
        Text {
            width: parent.width
            // The question says what it does; most agent requests are one
            // Undo step, so a blanket "can't be undone" was wrong for them.
            text: dialog.question
            color: Style.text
            font.pixelSize: Style.body
            wrapMode: Text.Wrap
        }
        buttons: [
            PButton { text: qsTr("Deny"); onClicked: dialog.reply(false) },
            PButton { objectName: "agentAllow"; text: qsTr("Allow"); primary: true; onClicked: dialog.reply(true) }
        ]
    }
}
