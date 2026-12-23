import QtQuick
import QtQuick.Layouts

// Preferences > Appearance's looks and colors: the themes, three modeled on
// other editors, looks of one's own (saved, imported, exported), and every
// color and the font by itself. All of it is plain preferences, so Cancel in
// the dialog puts them back; Style.qml turns them into the interface.
ColumnLayout {
    id: picker
    spacing: 10

    // What a look holds, with the values one that leaves it out gets.
    readonly property var lookKeys: ["appearanceTheme", "appearanceColors", "appearanceHighlight", "appearanceAccent", "appearanceBrightness",
                                     "appearanceInteractiveLevel", "appearanceFocusLevel", "appearanceFont", "appearanceFontSize", "appearancePanelRadius"]
    // The first three only switch the brightness and keep a color or a font
    // chosen by hand; the rest set everything.
    readonly property var builtInLooks: [
        { id: "darkest", name: qsTr("Darkest"), look: { appearanceTheme: "darkest" } },
        { id: "dark", name: qsTr("Dark"), look: { appearanceTheme: "dark" } },
        { id: "light", name: qsTr("Light"), look: { appearanceTheme: "light" } },
        // Source Sans is Adobe's own open typeface, the nearest to Premiere's
        // Adobe Clean; it runs small, hence 12. Clips keep Premiere's labels.
        { id: "premiere", name: "Premiere Pro", look: {
            appearanceTheme: "dark", appearanceHighlight: "custom", appearanceAccent: "#0d66d0", appearanceFont: "Source Sans 3", appearanceFontSize: 12,
            appearancePanelRadius: 4,
            appearanceColors: { panel: "#1d1d1d", window: "#0e0e0e", text: "#e3e3e3", focus: "#378ef0", timeline: "#1a1a1a", playhead: "#4096f3" } } },
        { id: "finalcut", name: "Final Cut Pro", look: {
            appearanceTheme: "dark", appearanceHighlight: "custom", appearanceAccent: "#0a62d0", appearancePanelRadius: 6,
            appearanceColors: { panel: "#252527", window: "#131314", text: "#e8e8ea", focus: "#3d8bf2", timeline: "#1b1b1d", playhead: "#f0f0f0",
                                video: "#35608f", audio: "#2c7a57", title: "#6b4fa0", selected: "#ffcc00" } } },
        // Open Sans is the typeface Resolve itself uses.
        { id: "resolve", name: "DaVinci Resolve", look: {
            appearanceTheme: "dark", appearanceHighlight: "custom", appearanceAccent: "#cb3f31", appearanceFont: "Open Sans", appearancePanelRadius: 2,
            appearanceColors: { panel: "#28282e", window: "#17171a", text: "#dcdce0", focus: "#e64b3d", timeline: "#1f1f24", playhead: "#e64b3d",
                                video: "#4a6f94", audio: "#3f7d5a", title: "#7a5c9e", selected: "#ff6a55" } } }
    ]
    readonly property var savedLooks: (prefs.appearanceSavedLooks || []).filter(l => l && l.name && l.look)
        .map(l => ({ id: "saved:" + l.name, name: l.name, look: l.look, saved: true }))
    readonly property var looks: builtInLooks.concat(savedLooks)
    readonly property string currentId: prefs.appearanceLook !== "" && looks.some(l => l.id === prefs.appearanceLook) ? prefs.appearanceLook : prefs.appearanceTheme
    readonly property var current: looks.find(l => l.id === currentId) || builtInLooks[1]
    readonly property bool whole: current.look.appearanceHighlight !== undefined
    readonly property bool edited: {
        for (const k of lookKeys)
            if (!same(prefs[k], whole || k === "appearanceTheme" || k === "appearanceColors" ? wanted(current.look, k) : prefs[k]))
                return true
        return false
    }

    function wanted(look, key) { return look[key] !== undefined ? look[key] : prefs.defaultValue(key) }
    // Colors compare by content, whatever order their names come in.
    function same(a, b) {
        const flat = (v) => v !== null && typeof v === "object" ? JSON.stringify(Object.keys(v).sort().map(k => [k, String(v[k]).toLowerCase()])) : String(v).toLowerCase()
        return flat(a) === flat(b)
    }
    function apply(entry) {
        const next = { appearanceLook: /^(darkest|dark|light)$/.test(entry.id) ? "" : entry.id }
        const partial = entry.look.appearanceHighlight === undefined
        for (const k of lookKeys) {
            if (!partial || k === "appearanceTheme" || k === "appearanceColors")
                next[k] = wanted(entry.look, k)
            else if (whole && same(prefs[k], wanted(current.look, k)))
                next[k] = prefs.defaultValue(k) // the last look's doing, not a choice
        }
        prefs.setMany(next)
    }
    function setColor(key, value) {
        const colors = Object.assign({}, prefs.appearanceColors)
        if (value === "")
            delete colors[key]
        else
            colors[key] = value
        prefs.set("appearanceColors", colors)
    }
    // Dragging in a picker edits on every mouse move and a panel color
    // repaints the whole window, so edits land at most every 50 ms, the last
    // one always.
    property var waiting: ({})
    function edit(key, value) {
        waiting[key] = value
        if (!pace.running) {
            land()
            pace.start()
        }
    }
    function land() {
        const edits = waiting
        waiting = {}
        for (const k of Object.keys(edits))
            k === "primary" ? setPrimary(edits[k]) : setColor(k, edits[k])
        return Object.keys(edits).length > 0
    }
    Timer { id: pace; interval: 50; onTriggered: if (picker.land()) restart() }
    function setPrimary(value) { prefs.setMany({ appearanceHighlight: "custom", appearanceAccent: value }) }
    function hex(c) {
        const two = (v) => Math.round(v * 255).toString(16).padStart(2, "0")
        return "#" + two(c.r) + two(c.g) + two(c.b)
    }

    // The settings now in use, as a look.
    function snapshot() {
        const look = {}
        for (const k of lookKeys)
            look[k] = prefs[k]
        return look
    }
    function saveAs(name, look) {
        const list = (prefs.appearanceSavedLooks || []).filter(l => l.name !== name)
        list.push({ name: name, look: look })
        prefs.setMany({ appearanceSavedLooks: list, appearanceLook: "saved:" + name })
    }
    function removeSaved(name) {
        prefs.setMany({ appearanceSavedLooks: (prefs.appearanceSavedLooks || []).filter(l => l.name !== name), appearanceLook: "" })
    }
    // Only what a look may hold, each in its range: a file can say anything.
    function cleaned(raw) {
        if (!raw || typeof raw !== "object")
            return null
        const color = (v) => typeof v === "string" && /^#[0-9a-fA-F]{6}$/.test(v)
        const whole = (v, from, to, fallback) => typeof v === "number" && isFinite(v) ? Math.max(from, Math.min(to, Math.round(v))) : fallback
        const colors = {}
        for (const k of colorRows.map(r => r.key))
            if (raw.appearanceColors && color(raw.appearanceColors[k]))
                colors[k] = raw.appearanceColors[k].toLowerCase()
        return {
            appearanceTheme: ["darkest", "dark", "light"].includes(raw.appearanceTheme) ? raw.appearanceTheme : "dark",
            appearanceColors: colors,
            appearanceHighlight: ["blue", "accent", "custom"].includes(raw.appearanceHighlight) ? raw.appearanceHighlight : "blue",
            appearanceAccent: color(raw.appearanceAccent) ? raw.appearanceAccent.toLowerCase() : prefs.defaultValue("appearanceAccent"),
            appearanceBrightness: whole(raw.appearanceBrightness, -1, 2, 0),
            appearanceInteractiveLevel: whole(raw.appearanceInteractiveLevel, 0, 100, 100),
            appearanceFocusLevel: whole(raw.appearanceFocusLevel, 0, 100, 100),
            appearanceFont: typeof raw.appearanceFont === "string" ? raw.appearanceFont.slice(0, 100) : "",
            appearanceFontSize: whole(raw.appearanceFontSize, 10, 18, 11),
            appearancePanelRadius: whole(raw.appearancePanelRadius, 0, 16, 3)
        }
    }
    function importFrom(path) {
        const file = prefs.readJsonFile(path)
        const look = file && file.a1editTheme ? cleaned(file.look) : null
        if (!look) {
            toast.show(qsTr("That file isn't an A1Edit theme."))
            return
        }
        const name = String(file.name || path.split("/").pop().replace(/\.[^.]*$/, "")).slice(0, 60)
        saveAs(name, look)
        apply({ id: "saved:" + name, look: look })
        toast.show(qsTr("Theme “%1” imported.").arg(name))
    }
    function exportTo(path) {
        const file = path.endsWith(".a1theme") ? path : path + ".a1theme"
        const done = prefs.writeJsonFile(file, { a1editTheme: 1, name: picker.current.name, look: snapshot() })
        toast.show(done ? qsTr("Saved %1").arg(file.split("/").pop()) : qsTr("Couldn't save the theme."))
    }

    readonly property var colorRows: [
        { key: "panel", label: qsTr("Panels:"), now: Style.panel },
        { key: "window", label: qsTr("Background:"), now: Style.window },
        { key: "text", label: qsTr("Text:"), now: Style.text },
        { key: "focus", label: qsTr("Focus outline:"), now: Style.focus },
        { key: "timeline", label: qsTr("Timeline:"), now: Style.lane },
        { key: "playhead", label: qsTr("Playhead:"), now: Style.playhead },
        { key: "video", label: qsTr("Video clips:"), now: Style.labelColor(Style.defaultLabel("video"), Style.videoClip) },
        { key: "audio", label: qsTr("Audio clips:"), now: Style.labelColor(Style.defaultLabel("audio"), Style.audioClip) },
        { key: "title", label: qsTr("Titles:"), now: Style.labelColor(Style.defaultLabel("title"), Style.titleClip) },
        { key: "selected", label: qsTr("Selected clip outline:"), now: Style.clipOutline }
    ]

    component Label: Text {
        color: Style.text
        font.family: Style.font
        font.pixelSize: Style.body
        renderType: Text.NativeRendering
    }
    component Heading: Label {
        Layout.topMargin: 8
        color: Style.strong
        font.pixelSize: Style.title
        font.weight: Font.DemiBold
    }
    component FieldLabel: Label {
        Layout.preferredWidth: 220
        horizontalAlignment: Text.AlignRight
        wrapMode: Text.Wrap
    }
    component ResetButton: IconButton {
        icon: "resetArrow"
        iconSize: 13
        implicitWidth: 22
        implicitHeight: 20
        tip: qsTr("Back to the theme's own")
    }

    Heading { text: qsTr("Color Theme") }
    Flow {
        Layout.fillWidth: true
        Layout.leftMargin: 20
        spacing: 14
        Repeater {
            model: picker.looks.length
            Column {
                id: card
                required property int index
                readonly property var entry: picker.looks[index] || picker.builtInLooks[1]
                readonly property bool picked: entry.id === picker.currentId
                readonly property var colors: entry.look.appearanceColors || ({})
                readonly property string theme: entry.look.appearanceTheme || "dark"
                readonly property string sheet: colors.panel || (theme === "light" ? "#e2e2e2" : theme === "darkest" ? "#171717" : "#232323")
                readonly property bool bright: Style.luminance(Qt.color(sheet)) > 0.179
                readonly property string ink: colors.text || (bright ? "#1c1c1c" : "#ececec")
                spacing: 6
                Rectangle {
                    objectName: "theme_" + card.entry.id
                    width: 150
                    height: 92
                    radius: 6
                    color: card.colors.window || (card.theme === "light" ? "#ececec" : card.theme === "darkest" ? "#070707" : "#121212")
                    border.width: card.picked || activeFocus ? 2 : 1
                    border.color: activeFocus ? Style.focus : card.picked ? Style.accent : Style.fieldBorder
                    activeFocusOnTab: true
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: card.entry.name
                    Accessible.checked: card.picked
                    Accessible.onPressAction: picker.apply(card.entry)
                    Keys.onSpacePressed: picker.apply(card.entry)
                    Keys.onReturnPressed: picker.apply(card.entry)
                    // A miniature of the interface in that look: a list with
                    // a picked row, a monitor, and clips under the playhead.
                    Rectangle {
                        x: 8; y: 8; width: 48; height: 76; radius: 3
                        color: card.sheet
                        Rectangle { x: 5; y: 6; width: 38; height: 9; radius: 2; color: card.entry.look.appearanceAccent || "#087f90" }
                        Repeater {
                            model: 3
                            Rectangle { required property int index; x: 8; y: 21 + index * 10; width: 32 - index * 6; height: 4; radius: 2; color: card.ink; opacity: 0.6 }
                        }
                    }
                    Rectangle {
                        x: 60; y: 8; width: 82; height: 36; radius: 3
                        color: card.sheet
                        Rectangle { anchors.centerIn: parent; width: 44; height: 25; color: "#0b0b0b" }
                    }
                    Rectangle {
                        x: 60; y: 48; width: 82; height: 36; radius: 3
                        color: card.colors.timeline || card.sheet
                        Rectangle { x: 5; y: 5; width: 30; height: 11; radius: 2; color: card.colors.video || "#1e4a65"
                                    border.color: card.colors.selected || "transparent" }
                        Rectangle { x: 37; y: 5; width: 38; height: 11; radius: 2; color: card.colors.video || "#1e4a65" }
                        Rectangle { x: 5; y: 19; width: 70; height: 11; radius: 2; color: card.colors.audio || "#355517" }
                        Rectangle { x: 46; width: 1; height: parent.height; color: card.colors.playhead || card.entry.look.appearanceAccent || "#087f90" }
                    }
                    MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: picker.apply(card.entry) }
                }
                Label {
                    width: 150
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideRight
                    textFormat: Text.PlainText
                    text: card.entry.name
                    color: card.picked ? Style.strong : Style.text
                    font.weight: card.picked ? Font.DemiBold : Font.Normal
                }
            }
        }
    }
    RowLayout {
        Layout.leftMargin: 20
        spacing: 8
        PButton {
            objectName: "themeSave"
            compact: true
            text: qsTr("Save Theme…")
            onClicked: prompt.ask(qsTr("Save Theme"), picker.current.saved ? picker.current.name : qsTr("My Theme"),
                                  (name) => { if (name.trim() !== "") picker.saveAs(name.trim(), picker.snapshot()) })
        }
        PButton { compact: true; text: qsTr("Import…"); onClicked: win.chooseFile(false, qsTr("Import Theme"), "", qsTr("A1Edit themes"), ["*.a1theme"], (file) => picker.importFrom(file)) }
        PButton { compact: true; text: qsTr("Export…"); onClicked: win.chooseFile(true, qsTr("Export Theme"), picker.current.name + ".a1theme", qsTr("A1Edit themes"), ["*.a1theme"], (file) => picker.exportTo(file)) }
        PButton {
            compact: true
            visible: picker.current.saved === true
            text: qsTr("Delete")
            onClicked: {
                const name = picker.current.name
                confirm.ask(qsTr("Delete theme “%1”?").arg(name), qsTr("This can't be undone."), qsTr("Delete"), () => picker.removeSaved(name))
            }
        }
        PButton {
            objectName: "themeReset"
            compact: true
            visible: picker.edited
            text: qsTr("Undo Changes to “%1”").arg(picker.current.name)
            onClicked: picker.apply(picker.current)
        }
    }

    Heading { text: qsTr("Colors") }
    RowLayout {
        spacing: 12
        FieldLabel { text: qsTr("Primary color:") }
        ColorSwatch {
            objectName: "themePrimary"
            value: picker.hex(Style.highlightPick)
            dropperPurpose: "swatch:theme:primary"
            onEdited: (v) => picker.edit("primary", v)
        }
        PComboBox {
            readonly property var kinds: ["blue", "accent", "custom"]
            objectName: "themePrimaryKind"
            Layout.preferredWidth: 170
            model: [qsTr("A1 Ocean"), qsTr("Omarchy Accent"), qsTr("Custom")]
            currentIndex: Math.max(0, kinds.indexOf(prefs.appearanceHighlight))
            onActivated: (index) => prefs.set("appearanceHighlight", kinds[index])
        }
    }
    Label {
        Layout.leftMargin: 232
        Layout.fillWidth: true
        visible: picker.hex(Style.highlight) !== picker.hex(Style.highlightPick)
        text: qsTr("Drawn a little stronger than picked, so it stays visible on the panels.")
        color: Style.textDim
        font.pixelSize: Style.small
        wrapMode: Text.Wrap
    }
    // What the primary color does: a picked row, a value, a field in focus.
    RowLayout {
        spacing: 12
        FieldLabel { text: qsTr("Sample:") }
        Rectangle {
            objectName: "highlightSample"
            implicitWidth: sampleRow.implicitWidth + 24
            implicitHeight: 24
            radius: Style.menuRowRadius
            color: Style.accent
            Label { id: sampleRow; objectName: "highlightSampleText"; anchors.centerIn: parent; text: qsTr("Selected"); color: Style.accentText }
        }
        Label { text: "100.0"; color: Style.accentInk }
        Rectangle {
            implicitWidth: sampleField.implicitWidth + 20
            implicitHeight: 22
            radius: Style.radius
            color: Style.field
            border.color: Style.focus
            Label { id: sampleField; anchors.centerIn: parent; text: qsTr("Text") }
        }
    }
    GridLayout {
        columns: 2
        columnSpacing: 0
        rowSpacing: 8
        flow: GridLayout.TopToBottom
        rows: Math.ceil(picker.colorRows.length / 2)
        Repeater {
            // By count: the rows' colors change with every edit.
            model: picker.colorRows.length
            RowLayout {
                id: colorRow
                required property int index
                readonly property var entry: picker.colorRows[index]
                spacing: 12
                FieldLabel { text: colorRow.entry.label; Layout.preferredWidth: colorRow.index < 5 ? 220 : 150 }
                ColorSwatch {
                    objectName: "themeColor_" + colorRow.entry.key
                    value: Style.chosen(colorRow.entry.key) || picker.hex(Qt.color(colorRow.entry.now))
                    dropperPurpose: "swatch:theme:" + colorRow.entry.key
                    onEdited: (v) => picker.edit(colorRow.entry.key, v)
                }
                ResetButton {
                    opacity: Style.chosen(colorRow.entry.key) !== "" ? 1 : 0
                    enabled: opacity > 0
                    onClicked: picker.setColor(colorRow.entry.key, "")
                }
            }
        }
    }

    Heading { text: qsTr("Font") }
    RowLayout {
        spacing: 12
        FieldLabel { text: qsTr("Interface font:") }
        PComboBox {
            id: fontChoice
            objectName: "interfaceFontChoice"
            Layout.preferredWidth: 240
            readonly property var bundled: interfaceFont.bundled
            readonly property var values: ["", "system"].concat(bundled, Ui.fontFamilies().filter(f => !bundled.includes(f)))
            model: [Qt.platform.os === "osx" ? qsTr("Default (SF Pro)") : qsTr("Default (%1)").arg("Inter"), qsTr("System Font")].concat(values.slice(2))
            sections: [2, 2 + bundled.length]
            currentIndex: Math.max(0, values.indexOf(prefs.appearanceFont))
            onActivated: (index) => prefs.set("appearanceFont", values[index])
        }
    }
}
