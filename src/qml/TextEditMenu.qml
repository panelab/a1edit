import QtQuick
import QtQuick.Controls.Basic

// The context menu of every text field and text area, drawn as the app's
// other menus are. Qt's own (from Qt 6.9) came in its default style: black,
// tall rows with large icons, a white rim. One instance serves the whole
// app: Ui.openTextMenu() makes it the first time a field asks and points it
// at the field that was clicked.
PMenu {
    id: menu
    objectName: "textEditMenu"
    // The TextField or TextArea the menu acts on.
    property Item editor: null
    readonly property bool editable: editor !== null && !editor.readOnly
    readonly property bool selected: editor !== null && editor.selectedText !== ""
    // A password field never gives its text away.
    readonly property bool masked: editor !== null && editor.echoMode !== undefined && editor.echoMode !== TextInput.Normal
    // The selection survives the menu taking the keyboard (a field drops it
    // when it loses focus); the field's own setting comes back on close.
    property bool keptSelection: false

    function openFor(field, position) {
        if (visible)
            close()
        editor = field
        keptSelection = field.persistentSelection
        field.persistentSelection = true
        // A right click puts the keyboard in the field, as native fields do,
        // so Paste and Undo land where the user is looking.
        if (!field.activeFocus)
            field.forceActiveFocus()
        popup(field, position.x, position.y)
    }
    onClosed: {
        if (!editor)
            return
        const field = editor
        editor = null
        field.persistentSelection = keptSelection
        // The keyboard goes back to the field, after a command or Escape.
        if (field.visible && field.enabled)
            field.forceActiveFocus()
    }

    // Shortcuts as the platform writes them; they're the field's own keys
    // (Redo is Ctrl+Y on Windows, Shift+Cmd/Ctrl+Z elsewhere).
    PMenuItem {
        objectName: "textUndo"
        text: qsTr("Undo")
        shortcut: keymap.nativeText("Ctrl+Z")
        enabled: menu.editable && menu.editor.canUndo
        onTriggered: menu.editor.undo()
    }
    PMenuItem {
        objectName: "textRedo"
        text: qsTr("Redo")
        shortcut: keymap.nativeText(Qt.platform.os === "windows" ? "Ctrl+Y" : "Ctrl+Shift+Z")
        enabled: menu.editable && menu.editor.canRedo
        onTriggered: menu.editor.redo()
    }
    PMenuSeparator {}
    PMenuItem {
        objectName: "textCut"
        text: qsTr("Cut")
        shortcut: keymap.nativeText("Ctrl+X")
        enabled: menu.editable && menu.selected && !menu.masked
        onTriggered: menu.editor.cut()
    }
    PMenuItem {
        objectName: "textCopy"
        text: qsTr("Copy")
        shortcut: keymap.nativeText("Ctrl+C")
        enabled: menu.selected && !menu.masked
        onTriggered: menu.editor.copy()
    }
    PMenuItem {
        objectName: "textPaste"
        text: qsTr("Paste")
        shortcut: keymap.nativeText("Ctrl+V")
        enabled: menu.editable && menu.editor.canPaste
        onTriggered: menu.editor.paste()
    }
    PMenuItem {
        objectName: "textDelete"
        text: qsTr("Delete")
        enabled: menu.editable && menu.selected
        onTriggered: menu.editor.remove(menu.editor.selectionStart, menu.editor.selectionEnd)
    }
    PMenuSeparator {}
    PMenuItem {
        objectName: "textSelectAll"
        text: qsTr("Select All")
        shortcut: keymap.nativeText("Ctrl+A")
        enabled: menu.editor !== null && menu.editor.length > 0
        onTriggered: menu.editor.selectAll()
    }
}
