import QtQuick
import QtQuick.Layouts
Item {
    id: control; visible: false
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
            if (!dialog.visible) return
            dialog.answered = true
            dialog.close()
            Ui.toast(qsTr("The agent's request timed out and was denied."))
        }
    }
    PDialog {
        id: dialog; objectName: "agentConfirm"; width: 420; title: qsTr("Allow Agent Action?")
        property string question
        property bool answered: false
        function reply(yes) {
            answered = true
            agentBridge.answer(yes)
            close()
        }
        onClosed: if (!answered) agentBridge.answer(false)
        Text { width: parent.width; text: dialog.question; color: Style.text; font.pixelSize: Style.body; wrapMode: Text.Wrap }
        buttons: [
            PButton { text: qsTr("Deny"); onClicked: dialog.reply(false) },
            PButton { objectName: "agentAllow"; text: qsTr("Allow"); primary: true; onClicked: dialog.reply(true) }
        ]
    }
}
