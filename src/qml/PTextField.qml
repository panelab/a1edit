import QtQuick
import QtQuick.Controls.Basic
TextField {
    id: field; implicitHeight: 22; leftPadding: 7; rightPadding: 7; topPadding: 0; bottomPadding: 0; verticalAlignment: TextInput.AlignVCenter
    font.family: Style.font; font.pixelSize: Style.body; color: Style.text; placeholderTextColor: Style.textFaint; selectionColor: Style.accent
    selectedTextColor: Style.accentText; selectByMouse: true; persistentSelection: true; renderType: Text.NativeRendering
    background: Rectangle {
        radius: Style.radius; color: Style.field; border.width: 1
        border.color: field.activeFocus ? Style.focus : field.hovered ? Style.fieldBorderHover : Style.fieldBorder
    }
    ContextMenu.menu: null
    ContextMenu.onRequested: (position) => Ui.openTextMenu(field, position)
    signal escaped()
    Keys.onShortcutOverride: (event) => {
        if (event.key === Qt.Key_Escape || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) event.accepted = true
    }
    Keys.onEscapePressed: (event) => { field.escaped(); field.focus = false; event.accepted = false }
    onAccepted: field.focus = false
}
