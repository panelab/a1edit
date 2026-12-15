import QtQuick
QtObject {
    property string panel
    readonly property string prefix: "panel." + panel + "."
    readonly property var map: { keymap.revision; return keymap.prefixMap(prefix) }
    function commandFor(event) {
        if (Ui.activePanel !== panel) return ""
        const tab = event.key === Qt.Key_Backtab
        return map[keymap.sequenceFor(tab ? Qt.Key_Tab : event.key, tab ? (event.modifiers | Qt.ShiftModifier) : event.modifiers)] || ""
    }
    function override(event) {
        if (commandFor(event) !== "") event.accepted = true
    }
    function press(event) {
        const id = commandFor(event)
        if (id === "") return
        event.accepted = true
        Ui.run(id)
    }
}
