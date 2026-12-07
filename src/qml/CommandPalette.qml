import QtQuick
import QtQuick.Controls.Basic

// Command Palette (Ctrl+P): every command in the registry (menus, panels,
// tools), every video and audio effect (added to the selected clips) and
// every effect preset, found by typing a few letters of its name. Arrow keys
// pick, Enter runs, Escape closes. With nothing typed, the last few things
// run come first.
Popup {
    id: paletteBox
    required property var registry   // Main.qml's command registry
    property var items: []
    property var shown: []
    property int current: 0

    parent: Overlay.overlay
    modal: true
    dim: false
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    width: Math.min(620, parent ? parent.width - 40 : 620)
    height: Math.min(420, 40 + Math.max(1, shown.length) * 26 + 8)
    x: parent ? Math.round((parent.width - width) / 2) : 0
    y: 60
    padding: 0

    background: Rectangle {
        color: Style.menu
        border.color: Style.fieldBorder
        border.width: 1
        radius: Style.radius
    }

    function recent() {
        const stored = typeof prefs !== "undefined" ? prefs.screenPaletteRecent : undefined
        return Array.isArray(stored) ? stored : []
    }
    function remember(key) {
        const list = [key].concat(recent().filter(k => k !== key)).slice(0, 8)
        prefs.set("screenPaletteRecent", list)
    }

    // Everything the palette can run, built when it opens so new effects,
    // presets and remapped keys show.
    function collect() {
        const list = []
        for (const c of registry.list) {
            if (c.id.startsWith("internal.") || c.id.startsWith("general.") || c.id === "screen.commandPalette")
                continue
            list.push({ key: "c:" + c.id, label: c.label.replace(/\u2026$/, ""), detail: c.category, shortcut: keymap.shortcutText(c.id),
                        run: () => registry.run(c.id), enabled: () => registry.enabled(c.id) })
        }
        const ids = () => timeline.selection
        for (const e of timeline.effectCatalog()) {
            if (e.transition)
                continue
            list.push({ key: "e:" + e.type, label: e.name, detail: qsTr("Effect") + " · " + (e.category || "").split("/").slice(1).join(" / "),
                        shortcut: "", run: () => timeline.addEffect(ids(), e.type), enabled: () => ids().length > 0 })
        }
        for (const p of library.presets)
            list.push({ key: "p:" + p.path, label: p.name, detail: qsTr("Preset"), shortcut: "",
                        run: () => library.applyPreset(p.path, ids()), enabled: () => ids().length > 0 })
        items = list
    }

    // Letters in order, earlier and at word starts scoring higher; 0 when
    // they don't all appear.
    function score(text, query) {
        const t = text.toLowerCase()
        const at = t.indexOf(query)
        if (at >= 0)
            return 1000 - at * 2 - (t.length - query.length) * 0.1 + (at === 0 || t[at - 1] === " " ? 200 : 0)
        let i = 0, s = 0, last = -2
        for (let k = 0; k < t.length && i < query.length; ++k) {
            if (t[k] !== query[i])
                continue
            s += (k === last + 1 ? 6 : 1) + (k === 0 || t[k - 1] === " " || t[k - 1] === "/" ? 8 : 0)
            last = k
            ++i
        }
        return i === query.length ? s : 0
    }
    function filter(text) {
        const query = text.trim().toLowerCase()
        let list
        if (query === "") {
            const order = recent()
            list = items.slice().sort((a, b) => {
                const ra = order.indexOf(a.key), rb = order.indexOf(b.key)
                return (ra < 0 ? 999 : ra) - (rb < 0 ? 999 : rb)
            }).slice(0, 60)
        } else {
            list = items.map(item => ({ item: item, s: Math.max(score(item.label, query), score(item.detail + " " + item.label, query) * 0.5) }))
                        .filter(x => x.s > 0).sort((a, b) => b.s - a.s).slice(0, 60).map(x => x.item)
        }
        shown = list
        current = 0
        view.positionViewAtBeginning()
    }
    // Down past the last row comes round to the first, and Up the other
    // way, as Spotlight's list does.
    function step(by) {
        const n = shown.length
        if (n > 0)
            current = (current + by + n) % n
    }
    function runCurrent() {
        // Enter straight after typing: the list for what was typed first.
        if (filterTimer.running) {
            filterTimer.stop()
            filter(field.text)
        }
        const item = shown[current]
        if (!item)
            return
        if (!item.enabled()) {
            // Said, not silently ignored.
            Ui.toast(qsTr("“%1” isn't available now (select what it works on first).").arg(item.label))
            return
        }
        close()
        remember(item.key)
        item.run()
    }

    Timer { id: filterTimer; interval: 60; onTriggered: paletteBox.filter(field.text) }
    onAboutToShow: {
        collect()
        field.text = ""
        filterTimer.stop()
        filter("")
        field.forceActiveFocus()
    }
    onOpened: field.forceActiveFocus()

    contentItem: Item {
        PTextField {
            id: field
            objectName: "commandPaletteField"
            x: 8; y: 8
            width: parent.width - 16
            height: 26
            placeholderText: qsTr("Type a command, effect, preset or panel")
            // Scored once typing pauses (every command, effect and preset,
            // twice, on each letter before).
            onTextChanged: filterTimer.restart()
            // Up, Down, Tab and the page keys are the list's while the field
            // has the keyboard: claimed here before the app's shortcuts
            // (Up and Down go to edit points) take them.
            Keys.onShortcutOverride: (event) => {
                if ([Qt.Key_Up, Qt.Key_Down, Qt.Key_Tab, Qt.Key_Backtab, Qt.Key_PageUp, Qt.Key_PageDown].includes(event.key)
                    || ((event.key === Qt.Key_Home || event.key === Qt.Key_End) && (event.modifiers & Qt.ControlModifier)))
                    event.accepted = true
            }
            Keys.onPressed: (event) => {
                const page = Math.max(1, Math.floor(view.height / 26) - 1)
                const last = paletteBox.shown.length - 1
                if (event.key === Qt.Key_Down || (event.key === Qt.Key_Tab && !(event.modifiers & Qt.ShiftModifier)))
                    paletteBox.step(1)
                else if (event.key === Qt.Key_Up || event.key === Qt.Key_Backtab || (event.key === Qt.Key_Tab && (event.modifiers & Qt.ShiftModifier)))
                    paletteBox.step(-1)
                else if (event.key === Qt.Key_PageDown)
                    paletteBox.current = Math.max(0, Math.min(last, paletteBox.current + page))
                else if (event.key === Qt.Key_PageUp)
                    paletteBox.current = Math.max(0, paletteBox.current - page)
                else if (event.key === Qt.Key_Home && (event.modifiers & Qt.ControlModifier))
                    paletteBox.current = 0
                else if (event.key === Qt.Key_End && (event.modifiers & Qt.ControlModifier))
                    paletteBox.current = Math.max(0, last)
                else
                    return
                event.accepted = true
            }
            Keys.onReturnPressed: paletteBox.runCurrent()
            Keys.onEnterPressed: paletteBox.runCurrent()
            Keys.onEscapePressed: paletteBox.close()
            onEscaped: paletteBox.close()
        }
        ListView {
            id: view
            objectName: "commandPaletteList"
            x: 4
            y: 40
            width: parent.width - 8
            height: parent.height - 44
            clip: true
            model: paletteBox.shown.length
            currentIndex: paletteBox.current
            boundsBehavior: Flickable.StopAtBounds
            onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)
            delegate: Rectangle {
                id: row
                required property int index
                readonly property var item: paletteBox.shown[index] || ({ label: "", detail: "", shortcut: "", enabled: () => false })
                // Again when the selection changes behind the palette.
                readonly property bool on: { timeline.selection; Ui.projectSelection; return item.enabled() }
                width: view.width
                height: 26
                radius: 2
                // One highlight: the pointer moving over a row picks it, so
                // the keyboard's row and the hovered one never both show.
                color: index === paletteBox.current ? Style.accent : "transparent"
                Text {
                    x: 8
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - 16 - detailText.width - keyText.width - 16
                    elide: Text.ElideRight
                    text: row.item.label
                    color: index === paletteBox.current ? Style.accentText : row.on ? Style.text : Style.textFaint
                    font.family: Style.font
                    font.pixelSize: Style.body
                    renderType: Text.NativeRendering
                }
                Text {
                    id: detailText
                    anchors { right: keyText.left; rightMargin: 12; verticalCenter: parent.verticalCenter }
                    text: row.item.detail
                    color: index === paletteBox.current ? Style.accentText : Style.textFaint
                    font.family: Style.font
                    font.pixelSize: Style.small
                    renderType: Text.NativeRendering
                }
                Text {
                    id: keyText
                    anchors { right: parent.right; rightMargin: 8; verticalCenter: parent.verticalCenter }
                    text: row.item.shortcut
                    color: index === paletteBox.current ? Style.accentText : Style.textDim
                    font.family: Style.font
                    font.pixelSize: Style.small
                    renderType: Text.NativeRendering
                }
                MouseArea {
                    anchors.fill: parent
                    hoverEnabled: true
                    onPositionChanged: paletteBox.current = row.index
                    onClicked: { paletteBox.current = row.index; paletteBox.runCurrent() }
                }
            }
        }
        Text {
            visible: paletteBox.shown.length === 0
            x: 12; y: 46
            text: qsTr("No matches")
            color: Style.textFaint
            font.family: Style.font
            font.pixelSize: Style.body
        }
    }
}
