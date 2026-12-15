import QtQuick
import QtQuick.Controls.Basic
PMenu {
    id: menu; objectName: "textEditMenu"
    property Item editor: null
    readonly property bool editable: editor !== null && !editor.readOnly
    readonly property bool selected: editor !== null && editor.selectedText !== ""
    readonly property bool masked: editor !== null && editor.echoMode !== undefined && editor.echoMode !== TextInput.Normal
    property bool keptSelection: false
    function openFor(field, position) {
        if (visible) close()
        editor = field
        keptSelection = field.persistentSelection
        field.persistentSelection = true
        if (!field.activeFocus) field.forceActiveFocus()
        popup(field, position.x, position.y)
    }
    onClosed: {
        if (!editor) return
        const field = editor
        editor = null
        field.persistentSelection = keptSelection
        if (field.visible && field.enabled) field.forceActiveFocus()
    }
    PMenuItem {
        objectName: "textUndo"; text: qsTr("Undo"); shortcut: keymap.nativeText("Ctrl+Z"); enabled: menu.editable && menu.editor.canUndo
        onTriggered: menu.editor.undo()
    }
    PMenuItem {
        objectName: "textRedo"; text: qsTr("Redo"); shortcut: keymap.nativeText(Qt.platform.os === "windows" ? "Ctrl+Y" : "Ctrl+Shift+Z")
        enabled: menu.editable && menu.editor.canRedo
        onTriggered: menu.editor.redo()
    }
    PMenuSeparator {}
    PMenuItem {
        objectName: "textCut"; text: qsTr("Cut"); shortcut: keymap.nativeText("Ctrl+X"); enabled: menu.editable && menu.selected && !menu.masked
        onTriggered: menu.editor.cut()
    }
    PMenuItem { objectName: "textCopy"; text: qsTr("Copy"); shortcut: keymap.nativeText("Ctrl+C"); enabled: menu.selected && !menu.masked; onTriggered: menu.editor.copy() }
    PMenuItem {
        objectName: "textPaste"; text: qsTr("Paste"); shortcut: keymap.nativeText("Ctrl+V"); enabled: menu.editable && menu.editor.canPaste
        onTriggered: menu.editor.paste()
    }
    PMenuItem {
        objectName: "textDelete"; text: qsTr("Delete"); enabled: menu.editable && menu.selected
        onTriggered: menu.editor.remove(menu.editor.selectionStart, menu.editor.selectionEnd)
    }
    PMenuSeparator {}
    PMenuItem {
        objectName: "textSelectAll"; text: qsTr("Select All"); shortcut: keymap.nativeText("Ctrl+A"); enabled: menu.editor !== null && menu.editor.length > 0
        onTriggered: menu.editor.selectAll()
    }
}
