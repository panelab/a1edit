import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Keyboard Shortcuts, as Premiere lays it out: a preset menu with Save As,
// Delete, Import and Export; a drawn keyboard colored by what each key
// does under the modifiers I pick; every command with its keys below. Click
// + on a command and press a key to add it, drop a command on a key, or
// pick a key and assign the selected command; a key taken from another
// command says so and moves.
PDialog {
    id: dialog
    title: qsTr("Keyboard Shortcuts")
    categoryList: list
    // Roomy, within the window it opens over: the keyboard draws to the
    // width it's given (up to 34 px a key), the list gets the height.
    width: Math.min(1240, transientParent ? transientParent.width - 40 : 1240)
    bodyHeight: Math.min(820, transientParent ? transientParent.height - 150 : 820)
    property string filter: ""
    property string recording: ""
    property string notice: ""
    property var lastRemoved: null // {id, sequence}, for Undo in the notice line
    function removeWithUndo(id, sequence) {
        keymap.removeKey(id, sequence)
        lastRemoved = { id: id, sequence: sequence }
        notice = qsTr("Removed %1 from “%2”.").arg(keymap.nativeText(sequence)).arg(keymap.labelFor(id))
    }
    property string selectedCommand: ""
    property alias selectedKey: board.selectedKey
    property alias modifiers: board.modifiers

    // Which commands the list shows: "" all, "app" the application's,
    // "tools", or a panel's own (its scope name, as Keymap.scopeOf gives).
    property string scope: ""
    readonly property var scopes: {
        const out = [{ id: "", name: qsTr("All") }, { id: "app", name: qsTr("Application") }, { id: "tools", name: qsTr("Tools") }]
        for (const c of allCommands) {
            if (c.scope !== "" && !out.some(o => o.id === c.scope))
                out.push({ id: c.scope, name: c.category })
        }
        return out
    }
    function inScope(c) {
        return scope === "" || (scope === "app" ? c.scope === "" && c.category !== qsTr("Tools")
                                : scope === "tools" ? c.category === qsTr("Tools") : c.scope === scope)
    }
    // Every command once per key change (with its scope and search text),
    // not once per letter typed; built only while the window is up.
    property var allCommands: []
    function loadCommands() {
        const tools = qsTr("Tools")
        const list = keymap.commandList()
        for (const c of list) {
            c.scope = keymap.scopeOf(c.id)
            c.search = (c.label + "\n" + c.display.join(" ")).toLowerCase()
        }
        list.sort((a, b) => a.category === b.category ? 0 : a.category < b.category ? -1 : 1)
        allCommands = list
    }
    // The list as shown. Set, not bound, so the view keeps its place when a
    // key edit rebuilds it.
    property var rows: []
    function refreshRows() {
        const y = list.contentY
        const f = filter
        const key = findKey.toLowerCase()
        const found = allCommands.filter(c => inScope(c) && (key !== "" ? (c.display.some(d => d.toLowerCase() === key) || c.keys.some(k => k.toLowerCase() === key))
                                                                         : f === "" || c.search.indexOf(f) >= 0))
        // How many each group holds, for its header; a folded group keeps
        // one empty row so its header stays in the list. A search unfolds
        // everything it finds.
        const counts = {}
        for (const c of found)
            counts[c.category] = (counts[c.category] || 0) + 1
        groupCounts = counts
        const searching = f !== "" || key !== ""
        const shown = [], placed = {}
        for (const c of found) {
            if (!searching && folded[c.category]) {
                if (!placed[c.category]) {
                    placed[c.category] = true
                    shown.push({ category: c.category, placeholder: true, id: "", label: "", keys: [], display: [], modified: false })
                }
                continue
            }
            shown.push(c)
        }
        rows = shown
        list.contentY = Math.max(list.originY, Math.min(y, list.originY + Math.max(0, list.contentHeight - list.height)))
    }
    // Folded groups by name, and each group's size.
    property var folded: ({})
    property var groupCounts: ({})
    function toggleGroup(name, all) {
        const next = Object.assign({}, folded)
        if (all) {
            // Alt+click folds or unfolds every group at once.
            const fold = !folded[name]
            for (const c of allCommands)
                next[c.category] = fold
        } else {
            next[name] = !folded[name]
        }
        folded = next
        refreshRows()
    }
    // Find by key: the shortcut pressed while "Find by Key" listens, shown
    // exactly ("F" finds F, not every command with an f in it).
    property string findKey: ""
    property bool findingKey: false
    onFindKeyChanged: refreshRows()
    onScopeChanged: refreshRows()
    onFilterChanged: filterTimer.restart()
    Timer { id: filterTimer; interval: 120; onTriggered: dialog.refreshRows() }
    Connections {
        target: keymap
        enabled: dialog.visible
        function onChanged() { dialog.loadCommands(); dialog.refreshRows() }
    }
    // The last assignment that took a key from another command, for the
    // warning under the list: {sequence, id, owner, idKeys, ownerKeys}.
    property var conflict: null
    // Ctrl+Shift held while the dialog opens shows the Clipboard button.
    property bool clipboardButton: false
    onAboutToShow: {
        loadCommands()
        refreshRows()
        conflict = null
        pending = null
        notice = ""
        clipboardButton = (keymap.keyboardModifiers() & (Qt.ControlModifier | Qt.ShiftModifier)) === (Qt.ControlModifier | Qt.ShiftModifier)
        // Most visits are to find a command: the search has the keyboard.
        Qt.callLater(() => { searchField.forceActiveFocus(); searchField.selectAll() })
    }
    function selectCommand(id) {
        filter = ""
        searchField.text = ""
        filterTimer.stop()
        refreshRows()
        if (!rows.some(c => c.id === id))
            scope = ""
        selectedCommand = id
        const index = rows.findIndex(c => c.id === id)
        if (index >= 0)
            list.positionViewAtIndex(index, ListView.Center)
    }
    readonly property string customName: qsTr("Custom")
    readonly property var presetNames: keymap.currentPreset === "" ? [customName].concat(keymap.presets) : keymap.presets

    // The key on the drawn keyboard plus the modifiers held there, as a
    // sequence the keymap understands.
    // `held` adds the modifiers physically down (Qt flags), as when a
    // command is dropped on a key with Ctrl or Shift held.
    function sequenceFor(key, held) {
        const flags = held || 0
        const down = { Ctrl: (flags & Qt.ControlModifier) !== 0, Alt: (flags & Qt.AltModifier) !== 0,
                       Shift: (flags & Qt.ShiftModifier) !== 0, Meta: (flags & Qt.MetaModifier) !== 0 }
        const mods = board.order.filter(m => board.modifiers.includes(m) || down[m])
        return mods.concat([key]).join("+")
    }
    // A key already in use asks first: `pending` holds the assignment until
    // Reassign (or Enter) takes the key, Cancel (or Escape) leaves both
    // commands as they were. Taking it silently, with a warning after,
    // read as though the shortcut hadn't been set.
    property var pending: null
    function assign(id, sequence) {
        if (id === "" || sequence === "")
            return
        const owner = keymap.conflictFor(id, sequence)
        notice = ""
        if (owner !== "") {
            pending = { sequence: sequence, id: id, owner: owner }
            catcher.forceActiveFocus()
            return
        }
        keymap.addKey(id, sequence)
        conflict = null
    }
    function confirmPending() {
        if (!pending)
            return
        const p = pending
        pending = null
        conflict = { sequence: p.sequence, id: p.id, owner: p.owner, idKeys: keymap.keys(p.id), ownerKeys: keymap.keys(p.owner) }
        keymap.addKey(p.id, p.sequence)
    }
    function cancelPending() { pending = null }
    // The warning's Undo puts both commands' keys back; Clear takes the
    // key off the command I just gave it to, leaving it free.
    function undoConflict() {
        if (!conflict)
            return
        keymap.setKeys(conflict.id, conflict.idKeys)
        keymap.setKeys(conflict.owner, conflict.ownerKeys)
        conflict = null
    }
    function clearConflict() {
        if (!conflict)
            return
        keymap.removeKey(conflict.id, conflict.sequence)
        conflict = null
    }
    // Everything the picked key does, under any modifiers.
    readonly property var keyDetails: {
        const key = board.selectedKey
        if (key === "")
            return []
        const byMods = board.index[key] || {}
        const out = []
        for (const mods in byMods)
            for (const c of byMods[mods])
                out.push({ mods: mods, id: c.id, label: c.label, kind: c.kind, sequence: c.sequence })
        out.sort((a, b) => a.mods.length - b.mods.length || a.mods.localeCompare(b.mods))
        return out
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 8
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Text { text: qsTr("Keyboard Layout Preset:"); color: Style.text; font.pixelSize: Style.body; renderType: Text.NativeRendering }
            PComboBox {
                objectName: "keyboardPreset"
                Layout.preferredWidth: 220
                model: dialog.presetNames
                currentIndex: Math.max(0, dialog.presetNames.indexOf(keymap.currentPreset === "" ? dialog.customName : keymap.currentPreset))
                onActivated: (index) => {
                    const name = dialog.presetNames[index]
                    if (name !== dialog.customName && keymap.loadPreset(name))
                        dialog.notice = qsTr("Loaded “%1”.").arg(name)
                }
            }
            PButton {
                text: qsTr("Save As…")
                onClicked: prompt.ask(qsTr("Save Keyboard Preset"), keymap.presets.indexOf(keymap.currentPreset) > 2 ? keymap.currentPreset : qsTr("My Shortcuts"),
                                      (name) => { if (keymap.savePreset(name)) dialog.notice = qsTr("Saved “%1”.").arg(name.trim()) })
            }
            PButton {
                text: qsTr("Delete")
                enabled: keymap.presets.indexOf(keymap.currentPreset) > 2
                onClicked: {
                    const name = keymap.currentPreset
                    confirm.ask(qsTr("Delete “%1”?").arg(name), qsTr("The keys in use stay as they are."), qsTr("Delete"),
                                () => keymap.deletePreset(name))
                }
            }
            PButton { text: qsTr("Import…"); onClicked: win.openFiles("keyboardImport", qsTr("Import Keyboard Shortcuts"), false, qsTr("Keyboard shortcuts"), ["*.kys", "*.json"]) }
            PButton {
                text: qsTr("Export…")
                onClicked: win.saveFile("keyboardExport", qsTr("Export Keyboard Shortcuts"),
                                        (keymap.currentPreset || dialog.customName) + ".kys", qsTr("Keyboard shortcuts"), ["*.kys", "*.json"])
            }
            PButton {
                objectName: "keyboardClipboard"
                visible: dialog.clipboardButton
                text: qsTr("Clipboard")
                onClicked: { keymap.copyText(keymap.listText()); dialog.notice = qsTr("Copied every command and its keys.") }
            }
            Item { Layout.fillWidth: true }
        }
        // Find a command (or a key, "Shift+F") in the list, within a scope.
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            PTextField {
                id: searchField
                objectName: "keyboardSearch"
                Layout.fillWidth: true
                placeholderText: qsTr("Search commands or keys")
                onTextChanged: { dialog.findKey = ""; dialog.filter = text.toLowerCase() }
                Keys.onDownPressed: list.forceActiveFocus()
            }
            // Press a shortcut to see what it does, instead of typing its name.
            PButton {
                objectName: "findByKey"
                text: dialog.findingKey ? qsTr("Press a key…") : dialog.findKey !== "" ? qsTr("Key: %1  ×").arg(dialog.findKey) : qsTr("Find by Key")
                checked: dialog.findingKey || dialog.findKey !== ""
                onClicked: {
                    if (dialog.findKey !== "" && !dialog.findingKey) {
                        dialog.findKey = ""
                        return
                    }
                    dialog.recording = ""
                    dialog.findingKey = !dialog.findingKey
                    dialog.notice = dialog.findingKey ? qsTr("Press the shortcut to look up. Escape cancels.") : ""
                    if (dialog.findingKey)
                        catcher.forceActiveFocus()
                }
            }
            PComboBox {
                objectName: "keyboardScope"
                Layout.preferredWidth: 200
                model: dialog.scopes.map(s => s.name)
                currentIndex: Math.max(0, dialog.scopes.findIndex(s => s.id === dialog.scope))
                onActivated: (index) => {
                    dialog.scope = dialog.scopes[index].id
                    board.panelScope = dialog.scope === "app" || dialog.scope === "tools" ? "" : dialog.scope
                }
            }
        }

        // Modifier toggles and the legend.
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Text { text: qsTr("Modifiers:"); color: Style.textDim; font.pixelSize: Style.small }
            Repeater {
                // The Mac's own names: Qt's Ctrl is the Command key there.
                model: Qt.platform.os === "osx"
                       ? [["Ctrl", qsTr("⌘ Command")], ["Shift", qsTr("⇧ Shift")], ["Alt", qsTr("⌥ Option")], ["Meta", qsTr("⌃ Control")]]
                       : [["Ctrl", qsTr("Ctrl")], ["Shift", qsTr("Shift")], ["Alt", qsTr("Alt")], ["Meta", qsTr("Super")]]
                PButton {
                    required property var modelData
                    objectName: "modifier-" + modelData[0]
                    text: modelData[1]
                    primary: board.modifiers.includes(modelData[0])
                    onClicked: board.toggleModifier(modelData[0])
                }
            }
            Item { Layout.preferredWidth: 12 }
            // The legend wraps rather than running past the window's edge.
            Flow {
                Layout.fillWidth: true
                spacing: 6
                layoutDirection: Qt.RightToLeft
                LegendItem { text: qsTr("Used with other modifiers"); dot: true }
                LegendItem { text: qsTr("Both"); both: true }
                LegendItem { text: qsTr("Panel"); swatch: board.panelColor; visible: board.panelScope !== "" }
                LegendItem { text: qsTr("Tools"); swatch: board.toolColor }
                LegendItem { text: qsTr("Application"); swatch: board.appColor }
            }
        }
        RowLayout {
            visible: false
            Rectangle { width: 12; height: 12; radius: 2; color: board.appColor }
            Text { text: qsTr("Application"); color: Style.textDim; font.pixelSize: Style.small }
            Rectangle { width: 12; height: 12; radius: 2; color: board.toolColor; Layout.leftMargin: 8 }
            Text { text: qsTr("Tools"); color: Style.textDim; font.pixelSize: Style.small }
            Rectangle { width: 12; height: 12; radius: 2; color: board.panelColor; Layout.leftMargin: 8; visible: board.panelScope !== "" }
            Text { text: qsTr("Panel"); color: Style.textDim; font.pixelSize: Style.small; visible: board.panelScope !== "" }
            Row {
                Layout.leftMargin: 8
                Rectangle { width: 6; height: 12; color: board.appColor }
                Rectangle { width: 6; height: 12; color: board.toolColor }
            }
            Text { text: qsTr("Both"); color: Style.textDim; font.pixelSize: Style.small }
            Rectangle { width: 6; height: 6; radius: 3; color: Style.textDim; Layout.leftMargin: 8 }
            Text { text: qsTr("Used with other modifiers"); color: Style.textDim; font.pixelSize: Style.small }
        }

        KeyboardLayout {
            id: board
            objectName: "keyboardLayout"
            Layout.fillWidth: true
            Layout.preferredHeight: implicitHeight
            onCommandDropped: (id, key) => dialog.assign(id, dialog.sequenceFor(key, keymap.keyboardModifiers()))
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 8

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: Style.field
                border.color: Style.fieldBorder
                ListView {
                    WheelScroller {}
                    id: list
                    activeFocusOnTab: true
                    keyNavigationEnabled: true
                    Accessible.role: Accessible.List
                    Accessible.name: qsTr("Commands")
                    anchors.fill: parent
                    anchors.margins: 1
                    clip: true
                    model: dialog.rows
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: PScrollBar {}
                    section.property: "category"
                    section.delegate: Rectangle {
                        id: groupHeader
                        required property string section
                        readonly property bool folded: dialog.folded[section] === true && dialog.filter === "" && dialog.findKey === ""
                        width: ListView.view.width
                        height: 24
                        color: groupHover.hovered ? Style.hover : Style.raised
                        HoverHandler { id: groupHover; cursorShape: Qt.PointingHandCursor }
                        // Click folds the group; Alt+click folds or unfolds them all.
                        TapHandler { onTapped: (point) => dialog.toggleGroup(groupHeader.section, (point.modifiers & Qt.AltModifier) !== 0) }
                        Icon { x: 6; anchors.verticalCenter: parent.verticalCenter; name: "chevronRight"; size: 10; color: Style.textDim; rotation: groupHeader.folded ? 0 : 90 }
                        Text { anchors.verticalCenter: parent.verticalCenter; x: 22; text: groupHeader.section; color: Style.strong; font.pixelSize: Style.body; font.weight: Font.DemiBold; renderType: Text.NativeRendering }
                        Text {
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.right: parent.right
                            anchors.rightMargin: 14
                            text: dialog.groupCounts[groupHeader.section] || ""
                            color: Style.textFaint
                            font.pixelSize: Style.small
                            renderType: Text.NativeRendering
                        }
                    }
                    delegate: Rectangle {
                        id: line
                        required property var modelData
                        width: ListView.view.width
                        // A folded group's stand-in row: no height, nothing shown.
                        height: modelData.placeholder ? 0 : 28
                        visible: !modelData.placeholder
                        color: dialog.recording === modelData.id || dialog.selectedCommand === modelData.id ? Style.selection : hover.hovered ? Style.hover : "transparent"
                        HoverHandler { id: hover }
                        // Click picks the command; drag it onto a key to give it that key.
                        MouseArea {
                            anchors.fill: parent
                            drag.target: commandGhost
                            drag.threshold: 6
                            onPressed: (event) => {
                                dialog.selectedCommand = line.modelData.id
                                const p = mapToItem(commandGhost.parent, event.x, event.y)
                                commandGhost.x = p.x - 10
                                commandGhost.y = p.y - commandGhost.height / 2
                                commandGhost.commandId = line.modelData.id
                                commandGhost.label = line.modelData.label
                            }
                            drag.onActiveChanged: {
                                if (drag.active) {
                                    commandGhost.Drag.active = true
                                } else {
                                    commandGhost.Drag.drop()
                                    commandGhost.Drag.active = false
                                }
                            }
                        }
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 18
                            anchors.rightMargin: 8
                            spacing: 6
                            Text {
                                Layout.preferredWidth: Math.min(340, line.width * 0.42)
                                text: line.modelData.label + (line.modelData.modified ? "  •" : "")
                                color: Style.text
                                font.pixelSize: Style.body
                                elide: Text.ElideRight
                                renderType: Text.NativeRendering
                            }
                            Repeater {
                                model: line.modelData.keys
                                Rectangle {
                                    id: shortcut
                                    required property string modelData
                                    required property int index
                                    // One keycap per key ("Shift" "F"), so a
                                    // shortcut reads as the keys pressed, and a
                                    // remove button that comes forward on hover.
                                    readonly property var caps: String(line.modelData.display[index] || "").split("+").filter(k => k !== "")
                                    // A layout width of its own: the plain width was
                                    // ignored and the next item cut the key's text.
                                    Layout.preferredWidth: capsRow.implicitWidth + 30
                                    Layout.minimumWidth: capsRow.implicitWidth + 30
                                    Layout.preferredHeight: 22
                                    height: 22
                                    radius: 6
                                    color: chipHover.hovered ? Style.hover : "transparent"
                                    border.color: chipHover.hovered ? Style.fieldBorderHover : Style.fieldBorder
                                    HoverHandler { id: chipHover }
                                    Row {
                                        id: capsRow
                                        x: 3
                                        anchors.verticalCenter: parent.verticalCenter
                                        spacing: 3
                                        Repeater {
                                            model: shortcut.caps
                                            Rectangle {
                                                required property string modelData
                                                width: Math.max(18, cap.implicitWidth + 10)
                                                height: 16
                                                radius: 4
                                                color: Style.raised
                                                border.color: Style.fieldBorder
                                                Text {
                                                    id: cap
                                                    anchors.centerIn: parent
                                                    text: parent.modelData
                                                    color: Style.strong
                                                    font.family: Style.font
                                                    font.pixelSize: Style.small
                                                    font.weight: Font.Medium
                                                    renderType: Text.NativeRendering
                                                }
                                            }
                                        }
                                    }
                                    IconButton {
                                        anchors.right: parent.right
                                        anchors.rightMargin: 2
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 18; height: 18
                                        icon: "close"; iconSize: 8
                                        opacity: chipHover.hovered ? 1 : 0.45
                                        tip: qsTr("Remove this shortcut")
                                        onClicked: dialog.removeWithUndo(line.modelData.id, shortcut.modelData)
                                    }
                                }
                            }
                            IconButton {
                                objectName: "addShortcut"
                                icon: "plus"
                                iconSize: 11
                                // Says what it does, and that it's listening.
                                text: dialog.recording === line.modelData.id ? qsTr("Type shortcut…")
                                      : line.modelData.display.length === 0 ? qsTr("Add") : ""
                                flat: dialog.recording !== line.modelData.id
                                tip: qsTr("Add shortcut: click, then press the keys")
                                checked: dialog.recording === line.modelData.id
                                onClicked: {
                                    dialog.recording = line.modelData.id
                                    dialog.notice = qsTr("Press the new shortcut for “%1”: a key, or a mouse button (middle, back, forward), with any modifiers. Escape cancels.").arg(line.modelData.label)
                                    catcher.forceActiveFocus()
                                }
                            }
                            Item { Layout.fillWidth: true }
                            IconButton {
                                visible: line.modelData.modified
                                icon: "undo"
                                iconSize: 12
                                tip: qsTr("Restore default")
                                onClicked: keymap.resetCommand(line.modelData.id)
                            }
                        }
                    }
                }
            }

            // The picked key: what it does with each set of modifiers.
            Rectangle {
                Layout.preferredWidth: 280
                Layout.fillHeight: true
                color: Style.field
                border.color: Style.fieldBorder
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 8
                    spacing: 6
                    Text {
                        Layout.fillWidth: true
                        text: board.selectedKey === "" ? qsTr("Click a key to see its commands.") : qsTr("Key: %1").arg(keymap.nativeText(board.selectedKey) || board.selectedKey)
                        color: board.selectedKey === "" ? Style.textDim : Style.strong
                        font.pixelSize: Style.body
                        font.weight: Font.DemiBold
                        wrapMode: Text.Wrap
                    }
                    ListView {
                        WheelScroller {}
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        model: dialog.keyDetails
                        delegate: RowLayout {
                            required property var modelData
                            width: ListView.view.width
                            height: 24
                            spacing: 6
                            Rectangle { width: 8; height: 8; radius: 2; color: modelData.kind === "panel" ? board.panelColor : modelData.kind === "tool" ? board.toolColor : board.appColor }
                            Text {
                                Layout.preferredWidth: 80
                                text: modelData.mods === "" ? qsTr("(none)") : modelData.mods
                                color: modelData.mods === board.currentMods ? Style.strong : Style.textDim
                                font.pixelSize: Style.small
                                elide: Text.ElideRight
                            }
                            Text { Layout.fillWidth: true; text: modelData.label; color: Style.text; font.pixelSize: Style.small; elide: Text.ElideRight }
                            IconButton { icon: "close"; iconSize: 8; width: 18; height: 18; tip: qsTr("Remove"); onClicked: dialog.removeWithUndo(modelData.id, modelData.sequence) }
                        }
                    }
                    // The command picked in the list, on its own line (it used to
                    // sit in the button's text and run past the panel).
                    Text {
                        Layout.fillWidth: true
                        visible: dialog.selectedCommand !== ""
                        text: qsTr("Selected: %1").arg(keymap.labelFor(dialog.selectedCommand))
                        color: Style.textDim
                        font.pixelSize: Style.small
                        elide: Text.ElideRight
                    }
                    PButton {
                        objectName: "assignKey"
                        Layout.fillWidth: true
                        enabled: board.selectedKey !== "" && dialog.selectedCommand !== ""
                        text: dialog.selectedCommand === "" ? qsTr("Pick a command to assign")
                              : board.selectedKey === "" ? qsTr("Pick a key to assign")
                              : qsTr("Assign to %1").arg(keymap.nativeText(dialog.sequenceFor(board.selectedKey)))
                        onClicked: dialog.assign(dialog.selectedCommand, dialog.sequenceFor(board.selectedKey))
                    }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            visible: dialog.notice !== "" || dialog.conflict === null
            Text {
                Layout.fillWidth: true
                text: dialog.notice
                color: Style.warning
                font.pixelSize: Style.small
                wrapMode: Text.Wrap
                renderType: Text.NativeRendering
            }
            // A removed key can be put back (it went at once, no undo).
            PButton {
                visible: dialog.lastRemoved !== null
                compact: true
                text: qsTr("Undo")
                onClicked: {
                    const r = dialog.lastRemoved
                    dialog.lastRemoved = null
                    keymap.addKey(r.id, r.sequence)
                    dialog.notice = ""
                }
            }
        }
        // A key in use: which command has it, and the choice.
        Rectangle {
            objectName: "keyboardPending"
            visible: dialog.pending !== null
            Layout.fillWidth: true
            implicitHeight: 40
            radius: 6
            color: Qt.alpha(Style.warning, 0.12)
            border.color: Qt.alpha(Style.warning, 0.45)
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 6
                spacing: 8
                Text {
                    Layout.fillWidth: true
                    text: dialog.pending ? qsTr("%1 is already used by “%2”. Give it to “%3” instead?")
                                           .arg(keymap.nativeText(dialog.pending.sequence)).arg(keymap.labelFor(dialog.pending.owner)).arg(keymap.labelFor(dialog.pending.id)) : ""
                    color: Style.strong
                    font.pixelSize: Style.body
                    elide: Text.ElideRight
                }
                PButton { objectName: "pendingCancel"; text: qsTr("Cancel"); compact: true; onClicked: dialog.cancelPending() }
                PButton { objectName: "pendingReassign"; text: qsTr("Reassign"); compact: true; primary: true; onClicked: dialog.confirmPending() }
            }
        }
        // A key taken from another command: say which (click it to find
        // it in the list), with Undo and Clear.
        RowLayout {
            objectName: "keyboardConflict"
            visible: dialog.conflict !== null
            Layout.fillWidth: true
            spacing: 8
            Icon { name: "help"; size: 12; color: Style.warning }
            Text {
                text: dialog.conflict ? qsTr("%1 was in use by").arg(keymap.nativeText(dialog.conflict.sequence)) : ""
                color: Style.warning
                font.pixelSize: Style.small
                renderType: Text.NativeRendering
            }
            Text {
                text: dialog.conflict ? "“" + keymap.labelFor(dialog.conflict.owner) + "”" : ""
                color: Style.accentInk
                font.pixelSize: Style.small
                font.underline: ownerMouse.containsMouse
                renderType: Text.NativeRendering
                MouseArea { id: ownerMouse; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: dialog.selectCommand(dialog.conflict.owner) }
            }
            Text {
                Layout.fillWidth: true
                text: dialog.conflict ? qsTr("and now runs “%1”.").arg(keymap.labelFor(dialog.conflict.id)) : ""
                color: Style.warning
                font.pixelSize: Style.small
                elide: Text.ElideRight
                renderType: Text.NativeRendering
            }
            PButton { objectName: "conflictUndo"; text: qsTr("Undo"); onClicked: dialog.undoConflict() }
            PButton { objectName: "conflictClear"; text: qsTr("Clear"); onClicked: dialog.clearConflict() }
        }
    }
    // The command being dragged onto the keyboard.
    Rectangle {
        id: commandGhost
        property string commandId
        property string label
        parent: dialog.contentItem
        visible: Drag.active
        z: 100
        width: ghostText.implicitWidth + 20
        height: 22
        radius: Style.radius
        color: Qt.alpha(Style.accent, 0.9)
        Drag.keys: ["a1edit/command"]
        Drag.hotSpot.x: 10
        Drag.hotSpot.y: 11
        Text { id: ghostText; anchors.centerIn: parent; text: commandGhost.label; color: Style.accentText; font.pixelSize: Style.small }
    }
    // While recording, a mouse button past left and right (middle, back,
    // forward, extras) with its modifiers becomes the shortcut. Left and
    // right clicks pass through to the dialog.
    MouseArea {
        objectName: "mouseRecorder"
        parent: dialog.contentItem
        anchors.fill: parent
        z: 90
        enabled: dialog.recording !== ""
        acceptedButtons: Qt.MiddleButton | Qt.BackButton | Qt.ForwardButton | Qt.ExtraButton3 | Qt.ExtraButton4
                         | Qt.ExtraButton5 | Qt.ExtraButton6 | Qt.ExtraButton7 | Qt.ExtraButton8 | Qt.ExtraButton9
        onPressed: (mouse) => {
            const sequence = keymap.mouseSequenceFor(mouse.button, mouse.modifiers)
            if (sequence === "")
                return
            dialog.assign(dialog.recording, sequence)
            dialog.recording = ""
            if (!dialog.pending)
                dialog.notice = ""
        }
    }
    component LegendItem: Row {
        property string text
        property color swatch: "transparent"
        property bool both: false
        property bool dot: false
        spacing: 4
        height: 16
        Rectangle { visible: !parent.both && !parent.dot; width: 12; height: 12; radius: 2; color: parent.swatch; anchors.verticalCenter: parent.verticalCenter }
        Row {
            visible: parent.both
            anchors.verticalCenter: parent.verticalCenter
            Rectangle { width: 6; height: 12; color: board.appColor }
            Rectangle { width: 6; height: 12; color: board.toolColor }
        }
        Rectangle { visible: parent.dot; width: 6; height: 6; radius: 3; color: Style.textDim; anchors.verticalCenter: parent.verticalCenter }
        Text { text: parent.text; color: Style.textDim; font.pixelSize: Style.small; anchors.verticalCenter: parent.verticalCenter; rightPadding: 6 }
    }
    // Captures the next key press while recording.
    Item {
        id: catcher
        focus: dialog.recording !== "" || dialog.pending !== null || dialog.findingKey
        // A click elsewhere ends recording (the catcher lost the keyboard,
        // "Type shortcut…" stayed up and took nothing).
        onActiveFocusChanged: {
            if (!activeFocus && dialog.recording !== "" && dialog.pending === null) { dialog.recording = ""; dialog.notice = "" }
            if (!activeFocus && dialog.findingKey) { dialog.findingKey = false; dialog.notice = "" }
        }
        Keys.onPressed: (event) => {
            if (dialog.pending) {
                event.accepted = true
                if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                    dialog.confirmPending()
                else if (event.key === Qt.Key_Escape)
                    dialog.cancelPending()
                return
            }
            if (dialog.findingKey) {
                event.accepted = true
                if (event.key === Qt.Key_Escape) {
                    dialog.findingKey = false
                    dialog.notice = ""
                    return
                }
                const pressed = keymap.sequenceFor(event.key, event.modifiers)
                if (pressed === "")
                    return // a modifier alone: keep listening
                searchField.text = ""
                dialog.findKey = pressed
                dialog.findingKey = false
                dialog.notice = ""
                return
            }
            if (dialog.recording === "")
                return
            event.accepted = true
            if (event.key === Qt.Key_Escape) {
                dialog.recording = ""
                dialog.notice = ""
                return
            }
            // Numpad + and - type relative timecodes ("+15"), so they stay free.
            if ((event.modifiers & Qt.KeypadModifier) && (event.key === Qt.Key_Plus || event.key === Qt.Key_Minus)) {
                dialog.notice = qsTr("Numpad + and - are reserved for entering relative timecode.")
                return
            }
            const sequence = keymap.sequenceFor(event.key, event.modifiers)
            if (sequence === "")
                return
            dialog.assign(dialog.recording, sequence)
            dialog.recording = ""
        }
    }
    footerLeft: PButton {
        text: qsTr("Reset All to Defaults")
        onClicked: confirm.ask(qsTr("Reset all shortcuts to defaults?"), qsTr("Every custom shortcut is removed; this can't be undone."), qsTr("Reset"), () => keymap.resetAll())
    }
    buttons: PButton { text: qsTr("OK"); primary: true; onClicked: { dialog.recording = ""; dialog.close() } }
}
